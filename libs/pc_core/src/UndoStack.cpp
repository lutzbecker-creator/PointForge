#include <pc/core/UndoStack.h>
#include <QDateTime>

namespace pc::core {

void UndoStack::registerSubsystem(const QString& name, std::function<std::any()> capture,
                                  std::function<void(const std::any&)> restore,
                                  std::function<bool(const std::any&, const std::any&)> same)
{
    m_subsystems.push_back({name, std::move(capture), std::move(restore), std::move(same)});
}

const UndoStack::Subsystem* UndoStack::find(const QString& name) const
{
    for (const auto& s : m_subsystems)
        if (s.name == name)
            return &s;
    return nullptr;
}

bool UndoStack::canMerge(const QString& subsystem, const QString& key) const
{
    if (key.isEmpty() || m_pos == 0 || m_pos != m_entries.size())
        return false;
    const Entry& top = m_entries[m_pos - 1];
    return top.subsystem == subsystem && top.key == key && QDateTime::currentMSecsSinceEpoch() - top.timeMs < 1000;
}

UndoStack::Scope::Scope(UndoStack* stack, const QString& subsystem, const QString& text, const QString& key)
    : m_subsystem(subsystem), m_text(text), m_key(key)
{
    if (!stack || stack->busy() || !stack->find(subsystem))
        return;                       // verschachtelt, waehrend Rueckgaengig oder unbekannt: nichts aufzeichnen
    m_stack = stack;
    ++stack->m_depth;
    m_merge = stack->canMerge(subsystem, key);
    if (!m_merge)
        m_before = stack->find(subsystem)->capture();
}

UndoStack::Scope::~Scope()
{
    if (!m_stack)
        return;
    --m_stack->m_depth;
    m_stack->commit(m_subsystem, m_text, m_key, std::move(m_before), m_stack->find(m_subsystem)->capture(), m_merge);
}

void UndoStack::commit(const QString& subsystem, const QString& text, const QString& key, std::any before, std::any after,
                       bool merge)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!merge)
        if (const Subsystem* s = find(subsystem); s && s->same && s->same(before, after))
            return;                                    // nichts geaendert
    if (merge && m_pos > 0) {
        m_entries[m_pos - 1].after = std::move(after);
        m_entries[m_pos - 1].timeMs = now;
    } else {
        m_entries.resize(m_pos);                       // Wiederherstellen-Teil verwerfen
        m_entries.push_back({subsystem, text, key, std::move(before), std::move(after), now});
        if (m_entries.size() > kLimit)
            m_entries.erase(m_entries.begin());
        m_pos = m_entries.size();
    }
    emit changed();
}

bool UndoStack::beginBlock(const QString& subsystem, const QString& text)
{
    if (m_block || busy() || !find(subsystem))
        return false;
    m_block = std::make_unique<Scope>(this, subsystem, text);
    return true;
}

void UndoStack::endBlock()
{
    m_block.reset();                 // der Scope schreibt den Schritt beim Zerstoeren
}

bool UndoStack::undo()
{
    if (!canUndo() || busy())
        return false;
    const Entry& e = m_entries[m_pos - 1];
    if (const Subsystem* s = find(e.subsystem)) {
        m_restoring = true;
        s->restore(e.before);
        m_restoring = false;
    }
    --m_pos;
    emit changed();
    return true;
}

bool UndoStack::redo()
{
    if (!canRedo() || busy())
        return false;
    const Entry& e = m_entries[m_pos];
    if (const Subsystem* s = find(e.subsystem)) {
        m_restoring = true;
        s->restore(e.after);
        m_restoring = false;
    }
    ++m_pos;
    emit changed();
    return true;
}

void UndoStack::clear()
{
    if (m_entries.empty())
        return;
    m_entries.clear();
    m_pos = 0;
    emit changed();
}

}  // namespace pc::core
