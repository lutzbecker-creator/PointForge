#include <pc/gui/RegistrationDialogs.h>
#include <pc/core/ApplicationContext.h>
#include <pc/core/Translation.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <cmath>

namespace pc::gui {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

double angleFactor(int unit)
{
    return unit == 1 ? 180.0 / kPi : 200.0 / kPi;
}

QString formatParam(const core::TransformParam& p, double v, int angleUnit)
{
    const QLocale loc;
    if (p.isAngle)
        return QStringLiteral("%1 %2").arg(loc.toString(v * angleFactor(angleUnit), 'f', 6),
                                           angleUnit == 1 ? QStringLiteral("°") : QStringLiteral("gon"));
    return QStringLiteral("%1 %2").arg(loc.toString(v, 'f', 4), p.unit);
}

QString scanDisplayName(const core::ApplicationContext& ctx, const QString& scanId)
{
    if (const core::PointCloudDataset* ds = ctx.data().dataset(scanId))
        if (!ds->displayName.isEmpty())
            return ds->displayName;
    return scanId;
}

QStringList selectedScans(const core::ApplicationContext& ctx)
{
    QStringList out;
    for (const QString& sid : ctx.selection().stationList())
        if (const core::ScanStation* st = ctx.stations().station(sid))
            for (const QString& id : st->scanIds)
                if (!out.contains(id))
                    out << id;
    return out;
}

// ---------------------------------------------------------------------------------------------------------------

TransformDialog::TransformDialog(core::ApplicationContext& ctx, Target target, const QString& id, QWidget* parent)
    : QDialog(parent), m_ctx(ctx), m_target(target), m_id(id)
{
    setProperty("helpTopic", QStringLiteral("registrierung"));      // F1
    const core::RegistrationManager& reg = ctx.registration();
    m_angleUnit = ctx.settings().intValue(QStringLiteral("registration/angleUnit"));

    core::TransformSpec spec = reg.identitySpec(core::RegistrationManager::defaultModelId());
    QString title;
    if (target == Target::Scan) {
        title = QStringLiteral("Transformation – %1").arg(scanDisplayName(ctx, id));
        if (const core::ScanRegistration* r = reg.registration(id))
            spec = r->own;
    } else {
        const core::RegistrationGroup* g = reg.group(id);
        title = QStringLiteral("Transformation der Gruppe – %1").arg(g ? g->name : id);
        if (g)
            spec = g->transform;
    }
    setWindowTitle(title);
    setMinimumWidth(460);

    m_modelId = spec.modelId;
    m_combo = new QComboBox;
    for (const auto& m : reg.models())
        m_combo->addItem(m->name(), m->id());
    const int idx = m_combo->findData(spec.modelId);
    m_combo->setCurrentIndex(idx < 0 ? 0 : idx);

    m_description = new QLabel;
    m_description->setWordWrap(true);
    m_warning = new QLabel;
    m_warning->setWordWrap(true);
    m_warning->setStyleSheet(QStringLiteral("color: #b36b00;"));
    m_preview = new QLabel;
    m_preview->setTextInteractionFlags(Qt::TextSelectableByMouse);

    if (target == Target::Scan) {
        m_keep = new QCheckBox(QStringLiteral("Horizontale beibehalten (keine Neigung)"));
        m_keep->setToolTip(QStringLiteral("Scans bleiben normalerweise horizontal: Drehung um X (ω) und Y (φ) ist dann gesperrt, "
                                          "nur die Drehung um Z (κ) und die Verschiebungen sind möglich. Zum Ausrichten eines "
                                          "geneigten Scans abwählen."));
        m_keep->setChecked(reg.keepsHorizontal(id));
    }

    m_paramBox = new QWidget;
    m_form = new QFormLayout(m_paramBox);
    m_form->setContentsMargins(0, 0, 0, 0);

    auto* buttons = new QDialogButtonBox;
    auto* apply = buttons->addButton(QStringLiteral("Anwenden"), QDialogButtonBox::ApplyRole);
    auto* reset = buttons->addButton(QStringLiteral("Zurücksetzen"), QDialogButtonBox::ResetRole);
    QPushButton* bake = nullptr;
    if (target == Target::Group)
        bake = buttons->addButton(QStringLiteral("Auf Mitglieder übergeben"), QDialogButtonBox::ActionRole);
    auto* undoBtn = buttons->addButton(QStringLiteral("Rückgängig"), QDialogButtonBox::ActionRole);
    auto* redoBtn = buttons->addButton(QStringLiteral("Wiederherstellen"), QDialogButtonBox::ActionRole);
    auto* close = buttons->addButton(QStringLiteral("Schließen"), QDialogButtonBox::RejectRole);

    auto* lay = new QVBoxLayout(this);
    auto* top = new QFormLayout;
    top->addRow(QStringLiteral("Transformationsart:"), m_combo);
    lay->addLayout(top);
    lay->addWidget(m_description);
    if (m_keep)
        lay->addWidget(m_keep);
    lay->addWidget(m_paramBox);
    lay->addWidget(m_warning);
    lay->addWidget(m_preview);
    lay->addStretch(1);
    lay->addWidget(buttons);

    buildParams(spec.params);
    onModelChanged();      // Beschreibung und Vorschau; zerstoert die Parameter nicht, da die Art gleich ist

    connect(m_combo, &QComboBox::currentIndexChanged, this, [this] { onModelChanged(); });
    if (m_keep)
        connect(m_keep, &QCheckBox::toggled, this, [this](bool keep) {
            core::RegistrationManager& r = m_ctx.registration();
            r.setKeepHorizontal({m_id}, keep);
            updateTiltEnabled();
            if (keep) {
                const core::TransformSpec cur = currentSpec();
                const core::ITransformModel* model = r.model(cur.modelId);
                bool tilted = false;
                if (model) {
                    const auto defs = model->params();
                    for (size_t i = 0; i < defs.size() && i < cur.params.size(); ++i)
                        if ((defs[i].key == QLatin1String("omega") || defs[i].key == QLatin1String("phi")) && std::abs(cur.params[i]) > 1e-9)
                            tilted = true;
                }
                m_warning->setText(tilted ? QStringLiteral("Der Scan hat bereits eine Neigung (ω/φ). Sie bleibt erhalten, ist aber jetzt gesperrt; "
                                                           "zum Aufheben „Horizontale beibehalten“ abwählen, ω und φ auf 0 setzen und wieder anhaken.")
                                          : QString());
            } else {
                m_warning->setText(m_modelId == QLatin1String("four")
                                       ? QStringLiteral("Neigung ist erlaubt. Mit der Art „4 Parameter“ lässt sie sich nicht darstellen: "
                                                        "bitte „Starr, 6 Parameter“ wählen.")
                                       : QString());
            }
        });
    connect(apply, &QPushButton::clicked, this, [this] { applyNow(); });
    connect(reset, &QPushButton::clicked, this, [this] {
        buildParams(m_ctx.registration().identitySpec(m_modelId).params);
        m_warning->clear();
        updatePreview();
    });
    if (bake)
        connect(bake, &QPushButton::clicked, this, [this] {
            if (!applyNow())
                return;
            m_ctx.registration().bakeGroup(m_id);
            m_ctx.commands().record(QStringLiteral("register.group.bake group=") + core::CommandRegistry::quote(m_id));
            if (const core::RegistrationGroup* g = m_ctx.registration().group(m_id))
                buildParams(g->transform.params);
            updatePreview();
            m_warning->setText(QStringLiteral("Die Transformation wurde an die Mitglieder übergeben; die Gruppe ist wieder neutral."));
        });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    // Rueckgaengig/Wiederherstellen auch hier: Das Fenster ist modal, das Hauptfenster waere sonst nicht erreichbar.
    auto syncUndo = [this, undoBtn, redoBtn] {
        undoBtn->setEnabled(m_ctx.undo().canUndo());
        redoBtn->setEnabled(m_ctx.undo().canRedo());
        undoBtn->setToolTip(m_ctx.undo().canUndo() ? m_ctx.undo().undoText() : QString());
        redoBtn->setToolTip(m_ctx.undo().canRedo() ? m_ctx.undo().redoText() : QString());
    };
    auto doUndo = [this] { if (m_ctx.undo().undo()) reload(); };
    auto doRedo = [this] { if (m_ctx.undo().redo()) reload(); };
    connect(undoBtn, &QPushButton::clicked, this, doUndo);
    connect(redoBtn, &QPushButton::clicked, this, doRedo);
    auto* scUndo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Z")), this);
    scUndo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scUndo, &QShortcut::activated, this, doUndo);
    auto* scRedo = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Y")), this);
    scRedo->setContext(Qt::WidgetWithChildrenShortcut);
    connect(scRedo, &QShortcut::activated, this, doRedo);
    connect(&m_ctx.undo(), &core::UndoStack::changed, this, syncUndo);
    syncUndo();
}

// Liest Art und Parameter neu aus dem Projekt (nach Rueckgaengig/Wiederherstellen).
void TransformDialog::reload()
{
    const core::RegistrationManager& reg = m_ctx.registration();
    core::TransformSpec spec = reg.identitySpec(core::RegistrationManager::defaultModelId());
    if (m_target == Target::Scan) {
        if (const core::ScanRegistration* r = reg.registration(m_id))
            spec = r->own;
    } else if (const core::RegistrationGroup* g = reg.group(m_id)) {
        spec = g->transform;
    }
    m_modelId = spec.modelId;
    if (m_keep) {
        const QSignalBlocker block(m_keep);
        m_keep->setChecked(reg.keepsHorizontal(m_id));
    }
    {
        const QSignalBlocker block(m_combo);
        const int idx = m_combo->findData(spec.modelId);
        m_combo->setCurrentIndex(idx < 0 ? 0 : idx);
    }
    buildParams(spec.params);
    if (const core::ITransformModel* m = reg.model(m_modelId))
        m_description->setText(m->description());
    m_warning->clear();
    updatePreview();
}

void TransformDialog::buildParams(const std::vector<double>& internalValues)
{
    while (m_form->rowCount() > 0)
        m_form->removeRow(0);
    m_spins.clear();
    const core::ITransformModel* model = m_ctx.registration().model(m_modelId);
    if (!model)
        return;
    const auto defs = model->params();
    for (size_t i = 0; i < defs.size(); ++i) {
        auto* sp = new QDoubleSpinBox;
        sp->setRange(-1e9, 1e9);
        sp->setDecimals(defs[i].isAngle ? 6 : 4);
        sp->setSingleStep(defs[i].isAngle ? 0.001 : 0.01);
        sp->setSuffix(defs[i].isAngle ? (m_angleUnit == 1 ? QStringLiteral(" °") : QStringLiteral(" gon"))
                                      : QStringLiteral(" ") + defs[i].unit);
        sp->setKeyboardTracking(false);
        const double v = i < internalValues.size() ? internalValues[i] : defs[i].defaultValue;
        sp->setValue(defs[i].isAngle ? v * angleFactor(m_angleUnit) : v);
        connect(sp, &QDoubleSpinBox::valueChanged, this, [this] { updatePreview(); });
        m_form->addRow(QStringLiteral("%1  (%2):").arg(defs[i].title, defs[i].name), sp);
        m_spins.push_back(sp);
    }
    updateTiltEnabled();
}

// Bei "Horizontale beibehalten" sind die Neigungswinkel (ω, φ) gesperrt.
void TransformDialog::updateTiltEnabled()
{
    if (!m_keep)
        return;
    const core::ITransformModel* model = m_ctx.registration().model(m_modelId);
    if (!model)
        return;
    const auto defs = model->params();
    for (size_t i = 0; i < defs.size() && i < m_spins.size(); ++i) {
        const bool tilt = defs[i].key == QLatin1String("omega") || defs[i].key == QLatin1String("phi");
        m_spins[i]->setEnabled(!(tilt && m_keep->isChecked()));
    }
}

core::TransformSpec TransformDialog::currentSpec() const
{
    core::TransformSpec s;
    s.modelId = m_modelId;
    const core::ITransformModel* model = m_ctx.registration().model(m_modelId);
    if (!model)
        return s;
    const auto defs = model->params();
    for (size_t i = 0; i < defs.size() && i < m_spins.size(); ++i) {
        const double v = m_spins[i]->value();
        s.params.push_back(defs[i].isAngle ? v / angleFactor(m_angleUnit) : v);
    }
    return s;
}

void TransformDialog::onModelChanged()
{
    const QString newId = m_combo->currentData().toString();
    const core::RegistrationManager& reg = m_ctx.registration();
    if (newId != m_modelId) {
        // Die bisherige Lage in die neue Art uebernehmen, soweit sie dort darstellbar ist.
        const base::Matrix4d current = reg.matrixOf(currentSpec());
        const core::ITransformModel* next = reg.model(newId);
        std::vector<double> p;
        m_modelId = newId;
        if (next && next->fromMatrix(current, p)) {
            buildParams(p);
            m_warning->clear();
        } else {
            buildParams(reg.identitySpec(newId).params);
            m_warning->setText(QStringLiteral("Die bisherige Transformation lässt sich mit dieser Art nicht darstellen "
                                              "(z. B. Kippung bei 4 Parametern). Die Parameter wurden zurückgesetzt."));
        }
    }
    if (const core::ITransformModel* m = reg.model(m_modelId))
        m_description->setText(m->description());
    updatePreview();
}

void TransformDialog::updatePreview()
{
    const core::RegistrationManager& reg = m_ctx.registration();
    const QLocale loc;
    const core::TransformSpec spec = currentSpec();
    if (m_target == Target::Scan) {
        const core::ScanRegistration* r = reg.registration(m_id);
        const base::Matrix4d base = r ? r->base : m_ctx.transforms().get(m_id);
        base::Matrix4d g = base::Matrix4d::Identity();
        QString groupText = QStringLiteral("keine Gruppe");
        if (r)
            if (const core::RegistrationGroup* grp = reg.group(r->groupId)) {
                g = reg.matrixOf(grp->transform);
                groupText = QStringLiteral("Gruppe „%1“ (deren Transformation wirkt zusätzlich)").arg(grp->name);
            }
        const base::Matrix4d eff = g * reg.matrixOf(spec) * base;
        m_preview->setText(QStringLiteral("<b>Standpunkt nach Anwendung</b> (Projektkoordinaten)<br>"
                                          "X = %1 m &nbsp; Y = %2 m &nbsp; Z = %3 m<br>"
                                          "Importlage: X = %4 m &nbsp; Y = %5 m &nbsp; Z = %6 m<br>%7")
                               .arg(loc.toString(eff(0, 3), 'f', 3), loc.toString(eff(1, 3), 'f', 3), loc.toString(eff(2, 3), 'f', 3),
                                    loc.toString(base(0, 3), 'f', 3), loc.toString(base(1, 3), 'f', 3), loc.toString(base(2, 3), 'f', 3),
                                    groupText));
    } else {
        m_preview->setText(QStringLiteral("Mitglieder: %1. Die Transformation wirkt auf alle Mitglieder gemeinsam, "
                                          "zusätzlich zu deren eigener Registrierung.")
                               .arg(reg.members(m_id).size()));
    }
}

bool TransformDialog::applyNow()
{
    const core::TransformSpec spec = currentSpec();
    const bool ok = m_target == Target::Scan ? m_ctx.registration().setScanTransform(m_id, spec)
                                             : m_ctx.registration().setGroupTransform(m_id, spec);
    if (!ok) {
        QMessageBox::information(this, core::uiText(QStringLiteral("Festgehalten")),
                                 core::uiText(QStringLiteral("Scan oder Gruppe ist festgehalten und lässt sich nicht ändern. "
                                                             "Die Festhaltung hebt man im Projektbrowser auf (Rechtsklick).")));
        return false;
    }
    m_ctx.commands().record(commandLine(spec));       // fuer Makros: dieselbe Eingabe als Befehlszeile
    updatePreview();
    return true;
}

// Die Eingabe als Befehlszeile, wie sie in der Befehlszeile oder in einem Makro stehen wuerde.
QString TransformDialog::commandLine(const core::TransformSpec& spec) const
{
    QStringList parts;
    parts << (m_target == Target::Scan ? QStringLiteral("register.transform") : QStringLiteral("register.group.transform"));
    parts << (m_target == Target::Scan ? QStringLiteral("scan=") : QStringLiteral("group=")) + core::CommandRegistry::quote(m_id);
    parts << QStringLiteral("model=") + spec.modelId;
    if (const core::ITransformModel* model = m_ctx.registration().model(spec.modelId)) {
        const auto defs = model->params();
        for (size_t i = 0; i < defs.size() && i < spec.params.size(); ++i) {
            const double v = defs[i].isAngle ? spec.params[i] * angleFactor(m_angleUnit) : spec.params[i];
            parts << defs[i].key + QLatin1Char('=') + QString::number(v, 'f', 6);
        }
    }
    if (m_keep)
        parts << QStringLiteral("keep=") + (m_keep->isChecked() ? QStringLiteral("ja") : QStringLiteral("nein"));
    parts << QStringLiteral("unit=") + (m_angleUnit == 1 ? QStringLiteral("grad") : QStringLiteral("gon"));
    return parts.join(QLatin1Char(' '));
}

// ---------------------------------------------------------------------------------------------------------------

RegistrationGroupsDialog::RegistrationGroupsDialog(core::ApplicationContext& ctx, QWidget* parent)
    : QDialog(parent), m_ctx(ctx)
{
    setProperty("helpTopic", QStringLiteral("gizmo-gruppen"));      // F1
    setWindowTitle(QStringLiteral("Registriergruppen"));
    resize(720, 440);

    m_groups = new QListWidget;
    m_members = new QListWidget;
    m_members->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_info = new QLabel;
    m_info->setWordWrap(true);

    auto* newBtn = new QPushButton(QStringLiteral("Neu aus Auswahl …"));
    newBtn->setToolTip(QStringLiteral("Legt eine Gruppe aus den Scans an, die im Viewer oder Projektbrowser gewählt sind."));
    auto* renameBtn = new QPushButton(QStringLiteral("Umbenennen …"));
    auto* removeBtn = new QPushButton(QStringLiteral("Auflösen"));
    removeBtn->setToolTip(QStringLiteral("Die Mitglieder behalten ihre aktuelle Lage."));
    auto* addBtn = new QPushButton(QStringLiteral("Auswahl hinzufügen"));
    auto* dropBtn = new QPushButton(QStringLiteral("Markierte entfernen"));
    auto* transBtn = new QPushButton(QStringLiteral("Transformation der Gruppe …"));
    auto* bakeBtn = new QPushButton(QStringLiteral("Auf Mitglieder übergeben"));
    bakeBtn->setToolTip(QStringLiteral("Schreibt die Gruppentransformation in die Registrierung jedes Mitglieds; "
                                       "die Gruppe wird danach neutral, die Lage bleibt gleich."));

    auto* left = new QVBoxLayout;
    left->addWidget(new QLabel(QStringLiteral("Gruppen")));
    left->addWidget(m_groups, 1);
    auto* lb = new QHBoxLayout;
    lb->addWidget(newBtn); lb->addWidget(renameBtn); lb->addWidget(removeBtn);
    left->addLayout(lb);

    auto* right = new QVBoxLayout;
    right->addWidget(new QLabel(QStringLiteral("Mitglieder")));
    right->addWidget(m_members, 1);
    auto* rb = new QHBoxLayout;
    rb->addWidget(addBtn); rb->addWidget(dropBtn);
    right->addLayout(rb);
    right->addWidget(transBtn);
    right->addWidget(bakeBtn);

    auto* cols = new QHBoxLayout;
    cols->addLayout(left, 1);
    cols->addLayout(right, 1);
    auto* close = new QPushButton(QStringLiteral("Schließen"));
    auto* lay = new QVBoxLayout(this);
    lay->addLayout(cols, 1);
    lay->addWidget(m_info);
    auto* cl = new QHBoxLayout;
    cl->addStretch(1);
    cl->addWidget(close);
    lay->addLayout(cl);

    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_groups, &QListWidget::currentRowChanged, this, [this] { refreshMembers(); });
    connect(&ctx.registration(), &core::RegistrationManager::changed, this, [this] {
        refreshGroups(currentGroup());
    });
    connect(&ctx.data(), &core::DataManager::datasetRenamed, this, [this] { refreshMembers(); });      // Scan umbenannt

    connect(newBtn, &QPushButton::clicked, this, [this] {
        const QStringList scans = selectedScans(m_ctx);
        if (scans.isEmpty()) {
            QMessageBox::information(this, windowTitle(),
                                     QStringLiteral("Es sind keine Scans gewählt. Bitte im Viewer (Auswahl) oder im Projektbrowser Scans wählen."));
            return;
        }
        bool ok = false;
        const QString name = QInputDialog::getText(this, windowTitle(), QStringLiteral("Name der Gruppe:"), QLineEdit::Normal,
                                                   QStringLiteral("Gruppe %1").arg(m_ctx.registration().groupCounter() + 1), &ok);
        if (!ok)
            return;
        const QString id = m_ctx.registration().createGroup(name, scans);
        refreshGroups(id);
    });
    connect(renameBtn, &QPushButton::clicked, this, [this] {
        const QString id = currentGroup();
        const core::RegistrationGroup* g = m_ctx.registration().group(id);
        if (!g)
            return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, windowTitle(), QStringLiteral("Neuer Name:"), QLineEdit::Normal, g->name, &ok);
        if (ok)
            m_ctx.registration().renameGroup(id, name);
    });
    connect(removeBtn, &QPushButton::clicked, this, [this] {
        const QString id = currentGroup();
        if (id.isEmpty())
            return;
        if (QMessageBox::question(this, windowTitle(),
                                  QStringLiteral("Gruppe auflösen? Die Mitglieder behalten ihre aktuelle Lage.")) == QMessageBox::Yes)
            m_ctx.registration().removeGroup(id);
    });
    connect(addBtn, &QPushButton::clicked, this, [this] {
        const QString id = currentGroup();
        const QStringList scans = selectedScans(m_ctx);
        if (id.isEmpty() || scans.isEmpty()) {
            QMessageBox::information(this, windowTitle(), QStringLiteral("Bitte eine Gruppe und Scans im Viewer oder Projektbrowser wählen."));
            return;
        }
        m_ctx.registration().addToGroup(id, scans);
    });
    connect(dropBtn, &QPushButton::clicked, this, [this] {
        QStringList ids;
        for (QListWidgetItem* it : m_members->selectedItems())
            ids << it->data(Qt::UserRole).toString();
        if (!ids.isEmpty())
            m_ctx.registration().removeFromGroup(ids);
    });
    connect(transBtn, &QPushButton::clicked, this, [this] {
        const QString id = currentGroup();
        if (id.isEmpty())
            return;
        TransformDialog dlg(m_ctx, TransformDialog::Target::Group, id, this);
        dlg.exec();
    });
    connect(bakeBtn, &QPushButton::clicked, this, [this] {
        const QString id = currentGroup();
        if (!id.isEmpty())
            m_ctx.registration().bakeGroup(id);
    });
    connect(m_members, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* it) {
        TransformDialog dlg(m_ctx, TransformDialog::Target::Scan, it->data(Qt::UserRole).toString(), this);
        dlg.exec();
    });

    refreshGroups();
}

QString RegistrationGroupsDialog::currentGroup() const
{
    const QListWidgetItem* it = m_groups->currentItem();
    return it ? it->data(Qt::UserRole).toString() : QString();
}

void RegistrationGroupsDialog::refreshGroups(const QString& keepId)
{
    const QSignalBlocker block(m_groups);
    m_groups->clear();
    int select = -1;
    for (const core::RegistrationGroup& g : m_ctx.registration().groups()) {
        auto* it = new QListWidgetItem(QStringLiteral("%1 (%2)").arg(g.name).arg(m_ctx.registration().members(g.id).size()));
        it->setData(Qt::UserRole, g.id);
        m_groups->addItem(it);
        if (g.id == keepId)
            select = m_groups->count() - 1;
    }
    if (select < 0 && m_groups->count() > 0)
        select = 0;
    m_groups->setCurrentRow(select);
    refreshMembers();
}

void RegistrationGroupsDialog::refreshMembers()
{
    m_members->clear();
    const QString id = currentGroup();
    for (const QString& scanId : m_ctx.registration().members(id)) {
        auto* it = new QListWidgetItem(scanDisplayName(m_ctx, scanId));
        it->setData(Qt::UserRole, scanId);
        m_members->addItem(it);
    }
    const core::RegistrationGroup* g = m_ctx.registration().group(id);
    if (g) {
        const core::ITransformModel* m = m_ctx.registration().model(g->transform.modelId);
        m_info->setText(QStringLiteral("Transformation der Gruppe: %1. Doppelklick auf ein Mitglied öffnet dessen Transformation.")
                            .arg(m ? m->name() : g->transform.modelId));
    } else {
        m_info->setText(QStringLiteral("Keine Gruppe vorhanden. Scans wählen und „Neu aus Auswahl“ verwenden."));
    }
}

QStringList RegistrationGroupsDialog::selectedScanIds() const
{
    return selectedScans(m_ctx);
}

}  // namespace pc::gui
