#include <pc/gui/OptionsDialog.h>
#include <pc/core/ApplicationContext.h>
#include <pc/gui/ProjectBrowser.h>
#include <pc/core/SettingsRegistry.h>
#include <QHeaderView>
#include <QJsonArray>
#include <QDialog>
#include <QListWidget>
#include <QJsonDocument>
#include <QTableWidget>
#include <pc/core/Translation.h>
#include <QCheckBox>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <functional>
#include <map>

namespace pc::gui {

using core::SettingDescriptor;
using core::SettingsRegistry;

namespace {
constexpr int kPathRole = Qt::UserRole + 1;
}

struct OptionsDialog::Impl {
    SettingsRegistry& reg;
    core::ApplicationContext* ctx = nullptr;      // fuer die Basisknoten der Projektfenster (optional)
    QTreeWidget*      tree = nullptr;
    QStackedWidget*   pages = nullptr;
    QLineEdit*        search = nullptr;
    std::map<QString, QTreeWidgetItem*> items;     // Kategoriepfad -> Baumeintrag
    std::map<QString, int>              pageIndex; // Kategoriepfad -> Seite

    struct Binding {
        const SettingDescriptor* desc;
        std::function<QVariant()> get;
        std::function<void(const QVariant&)> set;
    };
    std::vector<Binding> bindings;

    explicit Impl(SettingsRegistry& r) : reg(r) {}

    QTreeWidgetItem* ensureItem(const QString& path)
    {
        auto it = items.find(path);
        if (it != items.end())
            return it->second;
        const int cut = static_cast<int>(path.lastIndexOf('/'));
        QTreeWidgetItem* parent = cut > 0 ? ensureItem(path.left(cut)) : nullptr;
        auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
        item->setText(0, core::uiText(cut > 0 ? path.mid(cut + 1) : path));
        item->setData(0, kPathRole, path);
        item->setExpanded(true);
        items[path] = item;
        return item;
    }

    QWidget* makeEditor(const SettingDescriptor& d)
    {
        using T = SettingDescriptor::Type;
        switch (d.type) {
        case T::Bool: {
            auto* w = new QCheckBox;
            w->setChecked(reg.value(d.key).toBool());
            bindings.push_back({&d, [w] { return QVariant(w->isChecked()); },
                                [w](const QVariant& v) { w->setChecked(v.toBool()); }});
            return w;
        }
        case T::Int: {
            auto* w = new QSpinBox;
            w->setRange(static_cast<int>(d.minimum), static_cast<int>(d.maximum));
            if (!d.unit.isEmpty()) w->setSuffix(QStringLiteral(" ") + d.unit);
            w->setValue(reg.value(d.key).toInt());
            bindings.push_back({&d, [w] { return QVariant(w->value()); },
                                [w](const QVariant& v) { w->setValue(v.toInt()); }});
            return w;
        }
        case T::Double: {
            auto* w = new QDoubleSpinBox;
            w->setDecimals(d.decimals);
            w->setRange(d.minimum, d.maximum);
            if (!d.unit.isEmpty()) w->setSuffix(QStringLiteral(" ") + d.unit);
            w->setValue(reg.value(d.key).toDouble());
            bindings.push_back({&d, [w] { return QVariant(w->value()); },
                                [w](const QVariant& v) { w->setValue(v.toDouble()); }});
            return w;
        }
        case T::Choice: {
            auto* w = new QComboBox;
            for (const QString& c : d.choices)
                w->addItem(core::uiText(c));
            w->setCurrentIndex(reg.value(d.key).toInt());
            bindings.push_back({&d, [w] { return QVariant(w->currentIndex()); },
                                [w](const QVariant& v) { w->setCurrentIndex(v.toInt()); }});
            return w;
        }
        case T::Path: {
            auto* box = new QWidget;
            auto* lay = new QHBoxLayout(box);
            lay->setContentsMargins(0, 0, 0, 0);
            auto* edit = new QLineEdit(reg.value(d.key).toString());
            edit->setPlaceholderText(QStringLiteral("(Standard)"));
            auto* browse = new QToolButton;
            browse->setText(QStringLiteral("…"));
            lay->addWidget(edit, 1);
            lay->addWidget(browse);
            QObject::connect(browse, &QToolButton::clicked, box, [edit, box] {
                const QString dir = QFileDialog::getExistingDirectory(box, QStringLiteral("Ordner wählen"), edit->text());
                if (!dir.isEmpty())
                    edit->setText(dir);
            });
            bindings.push_back({&d, [edit] { return QVariant(edit->text()); },
                                [edit](const QVariant& v) { edit->setText(v.toString()); }});
            return box;
        }
        case T::Color: {
            auto* btn = new QPushButton;
            btn->setAutoDefault(false);
            auto paint = [btn](const QString& hex) {
                btn->setProperty("pfColor", hex);
                btn->setText(hex);
                const QColor c(hex);
                const QString fg = c.lightness() > 140 ? QStringLiteral("black") : QStringLiteral("white");
                btn->setStyleSheet(QStringLiteral("QPushButton { background-color: %1; color: %2; padding: 3px 14px; }")
                                       .arg(hex, fg));
            };
            paint(reg.value(d.key).toString());
            QObject::connect(btn, &QPushButton::clicked, btn, [btn, paint] {
                const QColor cur(btn->property("pfColor").toString());
                const QColor c = QColorDialog::getColor(cur, btn, QStringLiteral("Farbe wählen"));
                if (c.isValid())
                    paint(c.name());
            });
            bindings.push_back({&d, [btn] { return QVariant(btn->property("pfColor").toString()); },
                                [paint](const QVariant& v) { paint(v.toString()); }});
            return btn;
        }
        case T::Text: {
            if (d.key == QLatin1String("ui/projectWindows"))
                return makeProjectWindowsEditor(d);
            auto* w = new QLineEdit(reg.value(d.key).toString());
            bindings.push_back({&d, [w] { return QVariant(w->text()); },
                                [w](const QVariant& v) { w->setText(v.toString()); }});
            return w;
        }
        }
        return new QLabel;
    }

    // Tabelle der zusaetzlichen Projektfenster: Name und Basisknoten (Auswahlliste), Hinzufuegen/Entfernen.
    QWidget* makeProjectWindowsEditor(const SettingDescriptor& d)
    {
        auto* box = new QWidget;
        auto* lay = new QVBoxLayout(box);
        lay->setContentsMargins(0, 0, 0, 0);
        auto* info = new QLabel(QStringLiteral("Das Fenster „Projektbrowser“ mit dem ganzen Baum ist immer vorhanden. "
                                               "Hier lassen sich weitere Projektfenster anlegen, die nur den Teilbaum ab dem Basisknoten zeigen."));
        info->setWordWrap(true);
        lay->addWidget(info);
        auto* table = new QTableWidget(0, 2);
        table->setHorizontalHeaderLabels({QStringLiteral("Name"), QStringLiteral("Basisknoten")});
        table->horizontalHeader()->setStretchLastSection(true);
        table->setColumnWidth(0, 200);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        table->setMinimumHeight(180);
        lay->addWidget(table, 1);
        QList<QPair<QString, QString>> choices;
        if (ctx)
            choices = ProjectBrowser::baseNodeChoices(*ctx);
        if (choices.isEmpty())
            choices.append({QStringLiteral("(alles)"), QString()});
        // Basisknoten: eine Schaltflaeche je Zeile, die die Auswahl zeigt und eine Liste mit Haken (Mehrfachauswahl) oeffnet.
        auto summary = [choices](const QStringList& ids) {
            if (ids.isEmpty())
                return QStringLiteral("(alles)");
            QStringList names;
            for (const QString& id : ids) {
                QString n = id + QStringLiteral(" (nicht vorhanden)");
                for (const auto& c : choices)
                    if (c.second == id)
                        n = c.first;
                names << n;
            }
            return names.join(QStringLiteral("; "));
        };
        auto addRow = [table, choices, summary](const QString& name, const QStringList& baseIds) {
            const int r = table->rowCount();
            table->insertRow(r);
            table->setItem(r, 0, new QTableWidgetItem(name));
            auto* btn = new QPushButton(summary(baseIds));
            btn->setProperty("ids", baseIds);
            btn->setStyleSheet(QStringLiteral("text-align: left; padding: 2px 6px;"));
            btn->setToolTip(QStringLiteral("Knoten wählen (Mehrfachauswahl); keine Auswahl = alles"));
            table->setCellWidget(r, 1, btn);
            QObject::connect(btn, &QPushButton::clicked, table, [btn, choices, summary, table] {
                QDialog dlg(table->window());
                dlg.setWindowTitle(QStringLiteral("Basisknoten wählen"));
                auto* l = new QVBoxLayout(&dlg);
                l->addWidget(new QLabel(QStringLiteral("Das Projektfenster zeigt die Teilbäume ab den angehakten Knoten. Ohne Haken zeigt es alles.")));
                auto* list = new QListWidget;
                const QStringList cur = btn->property("ids").toStringList();
                for (const auto& c : choices) {
                    if (c.second.isEmpty())
                        continue;                           // "(alles)" ist keine Auswahl
                    auto* it = new QListWidgetItem(c.first, list);
                    it->setData(Qt::UserRole, c.second);
                    it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
                    it->setCheckState(cur.contains(c.second) ? Qt::Checked : Qt::Unchecked);
                }
                list->setMinimumSize(420, 320);
                l->addWidget(list, 1);
                auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
                QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
                QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
                l->addWidget(bb);
                if (dlg.exec() != QDialog::Accepted)
                    return;
                QStringList ids;
                for (int i = 0; i < list->count(); ++i)
                    if (list->item(i)->checkState() == Qt::Checked)
                        ids << list->item(i)->data(Qt::UserRole).toString();
                // Knoten, die es nicht mehr gibt, bleiben erhalten (sie lassen sich hier nicht abwaehlen, aber das Fenster zeigt sie nicht)
                btn->setProperty("ids", ids);
                btn->setText(summary(ids));
            });
        };
        auto load = [table, addRow](const QString& json) {
            table->setRowCount(0);
            const QJsonArray arr = QJsonDocument::fromJson(json.toUtf8()).array();
            for (const QJsonValue& v : arr) {
                const QJsonArray e = v.toArray();
                if (e.size() < 2)
                    continue;
                QStringList ids;                            // Liste oder (aeltere Form) ein Text
                if (e[1].isArray()) {
                    for (const QJsonValue& x : e[1].toArray())
                        ids << x.toString();
                } else if (!e[1].toString().isEmpty()) {
                    ids << e[1].toString();
                }
                addRow(e[0].toString(), ids);
            }
        };
        load(reg.value(d.key).toString());
        auto* btns = new QHBoxLayout;
        auto* add = new QPushButton(QStringLiteral("Hinzufügen"));
        auto* del = new QPushButton(QStringLiteral("Entfernen"));
        add->setAutoDefault(false);
        del->setAutoDefault(false);
        btns->addWidget(add);
        btns->addWidget(del);
        btns->addStretch(1);
        lay->addLayout(btns);
        QObject::connect(add, &QPushButton::clicked, table, [table, addRow] {
            addRow(QStringLiteral("Projektfenster %1").arg(table->rowCount() + 1), QStringList());
            table->editItem(table->item(table->rowCount() - 1, 0));
        });
        QObject::connect(del, &QPushButton::clicked, table, [table] {
            const int r = table->currentRow();
            if (r >= 0)
                table->removeRow(r);
        });
        bindings.push_back({&d,
                            [table] {
                                QJsonArray arr;
                                for (int r = 0; r < table->rowCount(); ++r) {
                                    const QString name = table->item(r, 0) ? table->item(r, 0)->text().trimmed() : QString();
                                    auto* btn = qobject_cast<QPushButton*>(table->cellWidget(r, 1));
                                    if (name.isEmpty() || !btn)
                                        continue;
                                    QJsonArray ids;
                                    for (const QString& id : btn->property("ids").toStringList())
                                        ids.append(id);
                                    arr.append(QJsonArray{name, ids});
                                }
                                return QVariant(QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
                            },
                            [load](const QVariant& v) { load(v.toString()); }});
        return box;
    }

    QWidget* makePage(const QString& path)
    {
        auto* content = new QWidget;
        auto* outer = new QVBoxLayout(content);
        auto* heading = new QLabel(QStringLiteral("<b>%1</b>").arg(core::uiText(path.section('/', -1)).toHtmlEscaped()));
        outer->addWidget(heading);

        auto* form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        bool any = false, restart = false;
        for (const SettingDescriptor& d : reg.all()) {
            if (d.category != path)
                continue;
            any = true;
            restart = restart || d.needsRestart;
            const QString title = core::uiText(d.title);
            auto* label = new QLabel(d.needsRestart ? title + QStringLiteral(" *") : title);
            QWidget* editor = makeEditor(d);
            if (!d.tooltip.isEmpty()) {
                const QString tip = core::uiText(d.tooltip);
                label->setToolTip(tip);
                editor->setToolTip(tip);
            }
            form->addRow(label, editor);
        }
        if (any) {
            outer->addLayout(form);
        } else {
            const QString note = core::uiText(reg.announcedCategories().value(path));
            const QString none = core::uiText(QStringLiteral("Hier gibt es noch keine Einstellungen."));
            auto* l = new QLabel(note.isEmpty() ? none : note + QStringLiteral("\n\n") + none);
            l->setWordWrap(true);
            l->setEnabled(false);
            outer->addWidget(l);
        }
        if (restart) {
            auto* l = new QLabel(core::uiText(QStringLiteral("* wirkt erst nach einem Neustart von PointForge")));
            l->setEnabled(false);
            outer->addWidget(l);
        }
        outer->addStretch(1);

        auto* scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(content);
        return scroll;
    }

    // true, wenn der Eintrag oder ein Unterpunkt zum Suchtext passt
    bool filter(QTreeWidgetItem* item, const QString& text)
    {
        const QString path = item->data(0, kPathRole).toString();
        bool match = text.isEmpty() || path.contains(text, Qt::CaseInsensitive) || item->text(0).contains(text, Qt::CaseInsensitive);
        for (const SettingDescriptor& d : reg.all())
            if (d.category == path
                && (d.title.contains(text, Qt::CaseInsensitive) || d.tooltip.contains(text, Qt::CaseInsensitive)
                    || core::uiText(d.title).contains(text, Qt::CaseInsensitive)
                    || core::uiText(d.tooltip).contains(text, Qt::CaseInsensitive)))
                match = true;
        for (int i = 0; i < item->childCount(); ++i)
            if (filter(item->child(i), text))
                match = true;
        item->setHidden(!match);
        return match;
    }

    bool apply()
    {
        bool restart = false;
        for (const Binding& b : bindings) {
            const QVariant before = reg.value(b.desc->key);
            reg.setValue(b.desc->key, b.get());
            if (b.desc->needsRestart && reg.value(b.desc->key) != before)
                restart = true;
        }
        return restart;
    }
};

OptionsDialog::OptionsDialog(SettingsRegistry& settings, QWidget* parent, core::ApplicationContext* ctx)
    : QDialog(parent), d(new Impl(settings))
{
    d->ctx = ctx;
    setWindowTitle(core::uiText(QStringLiteral("Optionen")));
    setProperty("helpTopic", QStringLiteral("optionen"));      // F1
    resize(900, 620);

    d->search = new QLineEdit;
    d->search->setPlaceholderText(core::uiText(QStringLiteral("Einstellung suchen …")));
    d->search->setClearButtonEnabled(true);

    d->tree = new QTreeWidget;
    d->tree->setHeaderHidden(true);
    d->pages = new QStackedWidget;

    // Kategorien aus Einstellungen und Ankuendigungen sammeln
    QStringList paths;
    for (const auto& s : settings.all())
        if (!paths.contains(s.category))
            paths << s.category;
    for (auto it = settings.announcedCategories().begin(); it != settings.announcedCategories().end(); ++it)
        if (!paths.contains(it.key()))
            paths << it.key();
    paths.sort(Qt::CaseInsensitive);
    for (const QString& p : paths)
        d->ensureItem(p);
    // Die Reihenfolge der obersten Ebene: Allgemein zuerst, sonst alphabetisch (wie sortiert).
    d->tree->sortItems(0, Qt::AscendingOrder);
    for (auto& [path, item] : d->items) {
        d->pageIndex[path] = d->pages->addWidget(d->makePage(path));
        item->setData(0, kPathRole, path);
    }

    QObject::connect(d->tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (!cur) return;
        const auto it = d->pageIndex.find(cur->data(0, kPathRole).toString());
        if (it != d->pageIndex.end())
            d->pages->setCurrentIndex(it->second);
    });
    QObject::connect(d->search, &QLineEdit::textChanged, this, [this](const QString& text) {
        for (int i = 0; i < d->tree->topLevelItemCount(); ++i)
            d->filter(d->tree->topLevelItem(i), text.trimmed());
    });

    auto* left = new QWidget;
    auto* leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 0, 0);
    leftLay->addWidget(d->search);
    leftLay->addWidget(d->tree, 1);

    auto* split = new QSplitter;
    split->addWidget(left);
    split->addWidget(d->pages);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({240, 660});

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Apply);
    auto* defaults = buttons->addButton(QStringLiteral("Seite auf Standard"), QDialogButtonBox::ResetRole);
    auto* allDefaults = buttons->addButton(QStringLiteral("Alles auf Standard"), QDialogButtonBox::ResetRole);
    auto* saveBtn = buttons->addButton(QStringLiteral("Einstellungen speichern …"), QDialogButtonBox::ActionRole);
    auto* loadBtn = buttons->addButton(QStringLiteral("Einstellungen laden …"), QDialogButtonBox::ActionRole);
    QObject::connect(allDefaults, &QPushButton::clicked, this, [this] {
        if (QMessageBox::question(this, QStringLiteral("Optionen"),
                                  QStringLiteral("Alle Einstellungen auf die Standardwerte zurücksetzen?\n"
                                                 "Die Werte werden mit „OK“ oder „Übernehmen“ gespeichert.")) != QMessageBox::Yes)
            return;
        for (const auto& b : d->bindings)
            b.set(b.desc->defaultValue);
    });
    QObject::connect(saveBtn, &QPushButton::clicked, this, [this] {
        QSettings qs("PointForge", "PointForge");
        const QString file = QFileDialog::getSaveFileName(this, QStringLiteral("Einstellungen speichern"),
            qs.value("options/lastFile", QStringLiteral("PointForge-Einstellungen.ini")).toString(),
            QStringLiteral("Einstellungen (*.ini)"));
        if (file.isEmpty())
            return;
        qs.setValue("options/lastFile", file);
        // Gespeichert werden die Werte, wie sie jetzt im Fenster stehen.
        QSettings f(file, QSettings::IniFormat);
        f.clear();
        f.setValue(QStringLiteral("PointForge/settingsVersion"), 1);
        for (const auto& b : d->bindings)
            f.setValue(QStringLiteral("options/") + b.desc->key, b.get());
        f.sync();
        if (f.status() != QSettings::NoError)
            QMessageBox::warning(this, QStringLiteral("Optionen"), QStringLiteral("Die Datei konnte nicht geschrieben werden."));
    });
    QObject::connect(loadBtn, &QPushButton::clicked, this, [this] {
        QSettings qs("PointForge", "PointForge");
        const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Einstellungen laden"),
            qs.value("options/lastFile").toString(), QStringLiteral("Einstellungen (*.ini);;Alle Dateien (*)"));
        if (file.isEmpty())
            return;
        qs.setValue("options/lastFile", file);
        const auto values = d->reg.readFile(file);
        if (values.isEmpty()) {
            QMessageBox::warning(this, core::uiText(QStringLiteral("Optionen")),
                                 core::uiText(QStringLiteral("Die Datei enthält keine bekannten Einstellungen.")));
            return;
        }
        for (const auto& b : d->bindings)
            if (values.contains(b.desc->key))
                b.set(values.value(b.desc->key));
        QMessageBox::information(this, core::uiText(QStringLiteral("Optionen")),
            core::uiText(QStringLiteral("%1 Einstellungen geladen. Mit „OK“ oder „Übernehmen“ werden sie wirksam.")).arg(values.size()));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (d->apply())
            QMessageBox::information(this, core::uiText(QStringLiteral("Optionen")),
                                     core::uiText(QStringLiteral("Einige Änderungen wirken erst nach einem Neustart von PointForge.")));
        accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    QObject::connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, this, [this] {
        if (d->apply())
            QMessageBox::information(this, core::uiText(QStringLiteral("Optionen")),
                                     core::uiText(QStringLiteral("Einige Änderungen wirken erst nach einem Neustart von PointForge.")));
    });
    QObject::connect(defaults, &QPushButton::clicked, this, [this] {
        const QTreeWidgetItem* cur = d->tree->currentItem();
        if (!cur) return;
        const QString path = cur->data(0, kPathRole).toString();
        for (const auto& b : d->bindings)
            if (b.desc->category == path)
                b.set(b.desc->defaultValue);    // erst beim Uebernehmen gespeichert
    });

    auto* lay = new QVBoxLayout(this);
    lay->addWidget(split, 1);
    lay->addWidget(buttons);

    // Zuletzt gewaehlte Seite und Fenstergroesse wiederherstellen
    QSettings s("PointForge", "PointForge");
    restoreGeometry(s.value("optionsDialog/geometry").toByteArray());
    const QString last = s.value("optionsDialog/page").toString();
    auto it = d->items.find(last);
    d->tree->setCurrentItem(it != d->items.end() ? it->second : (d->tree->topLevelItemCount() ? d->tree->topLevelItem(0) : nullptr));
}

OptionsDialog::~OptionsDialog()
{
    QSettings s("PointForge", "PointForge");
    s.setValue("optionsDialog/geometry", saveGeometry());
    if (const QTreeWidgetItem* cur = d->tree->currentItem())
        s.setValue("optionsDialog/page", cur->data(0, kPathRole).toString());
    delete d;
}

}  // namespace pc::gui
