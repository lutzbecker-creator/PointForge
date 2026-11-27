#include "ControlPointDialogs.h"
#include <pc/core/ControlPointManager.h>
#include <pc/core/CoordinateFile.h>
#include "PointTable.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSaveFile>
#include <QSettings>
#include <QSet>
#include <QStringDecoder>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

using namespace pc;
namespace cf = pc::core::coordfile;

namespace pfreg {

namespace {

QWidget* parentOf(core::ApplicationContext& ctx)
{
    return ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
}

// Datei lesen: UTF-8 (mit oder ohne Kennung), sonst Windows-1252/Latin-1 (alte Auswertesoftware, Excel-Export)
bool readTextFile(const QString& path, std::string& utf8, QString& err)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        err = QStringLiteral("Die Datei „%1“ lässt sich nicht öffnen.").arg(path);
        return false;
    }
    const QByteArray ba = f.readAll();
    QStringDecoder dec(QStringDecoder::Utf8);
    QString s = dec(ba);
    if (dec.hasError())
        s = QString::fromLatin1(ba);
    utf8 = s.toStdString();
    return true;
}

QString lastDir()
{
    return QSettings("PointForge", "PointForge").value("controlpoints/dir").toString();
}

void rememberDir(const QString& file)
{
    QSettings("PointForge", "PointForge").setValue("controlpoints/dir", QFileInfo(file).absolutePath());
}

QString fmt(double v, int decimals = 4)
{
    QLocale loc;
    loc.setNumberOptions(QLocale::OmitGroupSeparator);
    return loc.toString(v, 'f', decimals);
}

// Eingabe mit Komma oder Punkt
bool parseCell(const QString& text, double& v)
{
    const std::string s = text.trimmed().toStdString();
    return cf::parseNumber(s, true, v) || cf::parseNumber(s, false, v);
}

QString shortText(const QString& s, int n = 20)
{
    return s.size() > n ? s.left(n - 1) + QStringLiteral("…") : s;
}

core::ControlPointManager::ImportMode modeFromText(const QString& t, bool& ok)
{
    ok = true;
    const QString m = t.trimmed().toLower();
    if (m.isEmpty() || m == QLatin1String("ergaenzen") || m == QLatin1String("ergänzen") || m == QLatin1String("merge"))
        return core::ControlPointManager::ImportMode::Merge;
    if (m == QLatin1String("ersetzen") || m == QLatin1String("replace"))
        return core::ControlPointManager::ImportMode::Replace;
    if (m == QLatin1String("neue") || m == QLatin1String("nur-neue") || m == QLatin1String("add"))
        return core::ControlPointManager::ImportMode::AddOnly;
    ok = false;
    return core::ControlPointManager::ImportMode::Merge;
}

QString logImport(core::ApplicationContext& ctx, const core::ControlPointManager::ImportStats& st, int fileSkipped)
{
    const QString text = QStringLiteral("Sollkoordinaten eingelesen: %1 neu, %2 geändert, %3 unverändert%4. Gesamt: %5 Punkte.")
                             .arg(st.added).arg(st.updated).arg(st.unchanged)
                             .arg(fileSkipped + st.skipped > 0 ? QStringLiteral(", %1 Zeilen übersprungen").arg(fileSkipped + st.skipped) : QString())
                             .arg(ctx.controlPoints().count());
    ctx.log(text);
    return text;
}

// ---- Einlesen mit Vorschau ---------------------------------------------------------------------------------------

struct ImportState {
    std::string text;
    cf::Table table;
    cf::Mapping map;
    cf::ReadResult result;
};

}  // namespace

bool importControlPointsDialog(core::ApplicationContext& ctx, const QString& fileIn)
{
    QWidget* parent = parentOf(ctx);
    QString file = fileIn;
    if (file.isEmpty()) {
        file = QFileDialog::getOpenFileName(parent, QStringLiteral("Koordinatendatei einlesen"), lastDir(),
                                            QStringLiteral("Koordinatendateien (*.txt *.csv *.asc *.dat *.xyz *.pts *.cor *.prn *.tsv);;Alle Dateien (*)"));
        if (file.isEmpty())
            return false;
    }
    rememberDir(file);
    ImportState S;
    QString err;
    if (!readTextFile(file, S.text, err)) {
        QMessageBox::warning(parent, QStringLiteral("Koordinatendatei"), err);
        return false;
    }
    S.table = cf::parseTable(S.text);
    if (S.table.rows.empty()) {
        QMessageBox::warning(parent, QStringLiteral("Koordinatendatei"), QStringLiteral("Die Datei enthält keine Zeilen."));
        return false;
    }
    S.map = cf::guessMapping(S.table);

    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Koordinaten einlesen"));
    dlg.resize(780, 620);
    auto* lay = new QVBoxLayout(&dlg);
    auto* lblFile = new QLabel(QStringLiteral("<b>%1</b>").arg(QFileInfo(file).fileName().toHtmlEscaped()));
    lblFile->setToolTip(file);
    lay->addWidget(lblFile);

    auto* gFormat = new QGroupBox(QStringLiteral("Format"));
    auto* fForm = new QFormLayout(gFormat);
    auto* cbDelim = new QComboBox;
    cbDelim->addItem(QStringLiteral("Automatisch"), 0);
    cbDelim->addItem(QStringLiteral("Semikolon"), static_cast<int>(';'));
    cbDelim->addItem(QStringLiteral("Tabulator"), static_cast<int>('\t'));
    cbDelim->addItem(QStringLiteral("Komma"), static_cast<int>(','));
    cbDelim->addItem(QStringLiteral("Leerzeichen"), static_cast<int>(' '));
    auto* cbDec = new QComboBox;
    cbDec->addItem(QStringLiteral("Automatisch"), -1);
    cbDec->addItem(QStringLiteral("Komma (12,345)"), 1);
    cbDec->addItem(QStringLiteral("Punkt (12.345)"), 0);
    auto* cbHeader = new QCheckBox(QStringLiteral("Die erste Zeile ist eine Kopfzeile"));
    cbHeader->setChecked(S.table.headerRows == 1);
    fForm->addRow(QStringLiteral("Trennzeichen:"), cbDelim);
    fForm->addRow(QStringLiteral("Dezimalzeichen:"), cbDec);
    fForm->addRow(cbHeader);
    lay->addWidget(gFormat);

    auto* gCols = new QGroupBox(QStringLiteral("Spalten"));
    auto* fCols = new QFormLayout(gCols);
    QComboBox* cbCol[5];
    const char* colTitles[5] = {"Punktnummer:", "X (Rechtswert / Ost):", "Y (Hochwert / Nord):", "Z (Höhe):", "Beschreibung:"};
    for (int i = 0; i < 5; ++i) {
        cbCol[i] = new QComboBox;
        fCols->addRow(QString::fromUtf8(colTitles[i]), cbCol[i]);
    }
    cbCol[0]->setToolTip(QStringLiteral("Ohne Nummernspalte werden die Punkte 1, 2, 3 … genannt."));
    cbCol[1]->setToolTip(QStringLiteral("Landeskoordinaten mit Y als Rechtswert und X als Hochwert: hier die Spalte „Y“ wählen und bei Y die Spalte „X“."));
    lay->addWidget(gCols);

    auto* table = new QTableWidget;
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->verticalHeader()->setDefaultSectionSize(22);
    lay->addWidget(table, 1);
    auto* lblStatus = new QLabel;
    lblStatus->setWordWrap(true);
    lay->addWidget(lblStatus);

    const int existing = ctx.controlPoints().count();
    auto* gMode = new QGroupBox(QStringLiteral("Vorhandene Sollkoordinaten (%1)").arg(existing));
    auto* lMode = new QVBoxLayout(gMode);
    auto* rbMerge = new QRadioButton(QStringLiteral("Ergänzen; gleiche Nummern mit den neuen Koordinaten überschreiben"));
    auto* rbAdd = new QRadioButton(QStringLiteral("Nur neue Nummern ergänzen, vorhandene nicht ändern"));
    auto* rbReplace = new QRadioButton(QStringLiteral("Alle vorhandenen ersetzen"));
    rbMerge->setChecked(true);
    lMode->addWidget(rbMerge);
    lMode->addWidget(rbAdd);
    lMode->addWidget(rbReplace);
    gMode->setEnabled(existing > 0);
    lay->addWidget(gMode);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton* bOk = box->addButton(QStringLiteral("Einlesen"), QDialogButtonBox::AcceptRole);
    bOk->setDefault(true);
    lay->addWidget(box);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    bool busy = false;
    auto refreshResult = [&] {
        S.table.headerRows = (cbHeader->isChecked() && S.table.rows.size() >= 1) ? 1 : 0;
        S.map.number = cbCol[0]->currentData().toInt();
        S.map.x = cbCol[1]->currentData().toInt();
        S.map.y = cbCol[2]->currentData().toInt();
        S.map.z = cbCol[3]->currentData().toInt();
        S.map.description = cbCol[4]->currentData().toInt();
        const int dec = cbDec->currentData().toInt();
        if (dec >= 0)
            S.map.decimalComma = dec == 1;
        S.result = cf::extract(S.table, S.map);
        // Spaltenbeschriftung der Vorschau
        const int cols = static_cast<int>(S.table.columns());
        QStringList heads;
        for (int c = 0; c < cols; ++c) {
            QString h;
            if (c == S.map.number) h = QStringLiteral("Nr");
            else if (c == S.map.x) h = QStringLiteral("X");
            else if (c == S.map.y) h = QStringLiteral("Y");
            else if (c == S.map.z) h = QStringLiteral("Z");
            else if (c == S.map.description) h = QStringLiteral("Beschr.");
            heads << (h.isEmpty() ? QStringLiteral("(%1)").arg(c + 1) : h);
        }
        table->setColumnCount(cols);
        table->setHorizontalHeaderLabels(heads);
        const int shown = static_cast<int>(std::min<size_t>(S.table.rows.size(), 40));
        table->setRowCount(shown);
        for (int r = 0; r < shown; ++r)
            for (int c = 0; c < cols; ++c) {
                const auto& row = S.table.rows[static_cast<size_t>(r)];
                auto* it = new QTableWidgetItem(c < static_cast<int>(row.size()) ? QString::fromStdString(row[static_cast<size_t>(c)]) : QString());
                if (r < S.table.headerRows) {
                    QFont f = it->font();
                    f.setBold(true);
                    it->setFont(f);
                    it->setBackground(QColor(225, 225, 230));
                }
                table->setItem(r, c, it);
            }
        QString text = QStringLiteral("<b>%1 Punkte</b> werden eingelesen").arg(S.result.points.size());
        if (S.result.skipped > 0)
            text += QStringLiteral(", %1 Zeilen übersprungen").arg(S.result.skipped);
        text += QLatin1Char('.');
        int n = 0;
        for (const std::string& w : S.result.warnings) {
            if (n++ >= 4) {
                text += QStringLiteral("<br>… und weitere Hinweise");
                break;
            }
            text += QStringLiteral("<br>") + QString::fromStdString(w).toHtmlEscaped();
        }
        lblStatus->setText(text);
        bOk->setEnabled(!S.result.points.empty());
    };
    auto fillCombos = [&] {
        busy = true;
        const int cols = static_cast<int>(S.table.columns());
        const int ref = 0;                                  // Kopfzeile (falls vorhanden) oder erste Datenzeile als Beispiel
        const int values[5] = {S.map.number, S.map.x, S.map.y, S.map.z, S.map.description};
        for (int i = 0; i < 5; ++i) {
            cbCol[i]->clear();
            cbCol[i]->addItem(QStringLiteral("— keine —"), -1);
            for (int c = 0; c < cols; ++c) {
                const auto& row = S.table.rows[static_cast<size_t>(ref)];
                const QString sample = c < static_cast<int>(row.size()) ? shortText(QString::fromStdString(row[static_cast<size_t>(c)])) : QString();
                cbCol[i]->addItem(QStringLiteral("Spalte %1: %2").arg(c + 1).arg(sample), c);
            }
            const int idx = cbCol[i]->findData(values[i]);
            cbCol[i]->setCurrentIndex(idx < 0 ? 0 : idx);
        }
        busy = false;
    };
    // Trennzeichen, Dezimalzeichen oder Kopfzeile geaendert: neu zerlegen und die Spalten neu vermuten
    auto reparse = [&] {
        if (busy)
            return;
        const bool header = cbHeader->isChecked();
        S.table = cf::parseTable(S.text, static_cast<char>(cbDelim->currentData().toInt()));
        S.table.headerRows = (header && !S.table.rows.empty()) ? 1 : 0;
        S.map = cf::guessMapping(S.table);
        const int dec = cbDec->currentData().toInt();
        if (dec >= 0)
            S.map.decimalComma = dec == 1;
        fillCombos();
        refreshResult();
    };
    QObject::connect(cbDelim, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&](int) { reparse(); });
    QObject::connect(cbHeader, &QCheckBox::toggled, &dlg, [&](bool) { reparse(); });
    QObject::connect(cbDec, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&](int) {
        if (busy)
            return;
        refreshResult();
    });
    for (int i = 0; i < 5; ++i)
        QObject::connect(cbCol[i], QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&](int) {
            if (!busy)
                refreshResult();
        });
    fillCombos();
    refreshResult();

    if (dlg.exec() != QDialog::Accepted)
        return false;
    const auto mode = rbReplace->isChecked() ? core::ControlPointManager::ImportMode::Replace
                      : rbAdd->isChecked()   ? core::ControlPointManager::ImportMode::AddOnly
                                             : core::ControlPointManager::ImportMode::Merge;
    if (mode == core::ControlPointManager::ImportMode::Replace && existing > 0 &&
        QMessageBox::question(parent, QStringLiteral("Koordinaten einlesen"),
                              QStringLiteral("Die %1 vorhandenen Sollkoordinaten werden gelöscht und durch %2 Punkte aus der Datei ersetzt. Fortfahren?")
                                  .arg(existing).arg(S.result.points.size())) != QMessageBox::Yes)
        return false;
    const auto stats = ctx.controlPoints().importPoints(S.result.points, mode);
    const QString text = logImport(ctx, stats, S.result.skipped);
    if (ctx.windowHost())
        ctx.windowHost()->showStatusMessage(text);
    return true;
}

// ---- Bearbeitungsfenster -----------------------------------------------------------------------------------------

namespace {

enum Col { ColNumber = 0, ColX, ColY, ColZ, ColDesc, ColActive, ColRole, ColCount };
constexpr int kValueRole = Qt::UserRole;            // double: der genaue Wert
constexpr int kShownRole = Qt::UserRole + 1;        // QString: Text, wie er beim Fuellen angezeigt wurde

void setRow(QTableWidget* t, int row, const core::ControlPoint& p)
{
    auto num = [&](double v) {
        auto* it = new QTableWidgetItem(fmt(v));
        it->setData(kValueRole, v);
        it->setData(kShownRole, it->text());
        it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return it;
    };
    t->setItem(row, ColNumber, new QTableWidgetItem(p.number));
    t->setItem(row, ColX, num(p.x));
    t->setItem(row, ColY, num(p.y));
    t->setItem(row, ColZ, num(p.z));
    t->setItem(row, ColDesc, new QTableWidgetItem(p.description));
    auto* act = new QTableWidgetItem;
    act->setFlags((act->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsEditable);
    act->setCheckState(p.active ? Qt::Checked : Qt::Unchecked);
    act->setTextAlignment(Qt::AlignCenter);
    t->setItem(row, ColActive, act);
    auto* combo = new QComboBox;
    combo->addItem(QStringLiteral("Transformationspunkt"), 0);
    combo->addItem(QStringLiteral("Nur Passpunkt"), 1);
    combo->setCurrentIndex(p.role == core::ControlRole::Check ? 1 : 0);
    combo->setToolTip(QStringLiteral("Transformationspunkt: geht in die Registrierung ein. Nur Passpunkt: Kontrolle, der Restfehler wird nur gezeigt."));
    t->setCellWidget(row, ColRole, combo);
}

void fillTable(QTableWidget* t, const std::vector<core::ControlPoint>& pts)
{
    t->setRowCount(0);
    t->setRowCount(static_cast<int>(pts.size()));
    for (size_t i = 0; i < pts.size(); ++i)
        setRow(t, static_cast<int>(i), pts[i]);
}

// Tabelle lesen. Nicht gelesene oder doppelte Zeilen werden rot markiert; errors enthaelt die Meldungen.
std::vector<core::ControlPoint> readTable(QTableWidget* t, QStringList& errors)
{
    std::vector<core::ControlPoint> out;
    QSet<QString> seen;
    const QBrush bad(QColor(255, 200, 200));
    for (int r = 0; r < t->rowCount(); ++r) {
        for (int c = 0; c < ColCount; ++c)
            if (QTableWidgetItem* it = t->item(r, c))
                it->setBackground(QBrush());
        core::ControlPoint p;
        QTableWidgetItem* nrIt = t->item(r, ColNumber);
        p.number = nrIt ? nrIt->text().trimmed() : QString();
        bool ok = true;
        if (p.number.isEmpty()) {
            errors << QStringLiteral("Zeile %1: Die Punktnummer fehlt.").arg(r + 1);
            if (nrIt) nrIt->setBackground(bad);
            ok = false;
        } else if (seen.contains(core::ControlPointManager::key(p.number))) {
            errors << QStringLiteral("Zeile %1: Die Nummer %2 kommt mehrfach vor.").arg(r + 1).arg(p.number);
            if (nrIt) nrIt->setBackground(bad);
            ok = false;
        }
        double* v[3] = {&p.x, &p.y, &p.z};
        const char* names[3] = {"X", "Y", "Z"};
        for (int k = 0; k < 3; ++k) {
            QTableWidgetItem* it = t->item(r, ColX + k);
            if (!it) {
                ok = false;
                continue;
            }
            const double orig = it->data(kValueRole).toDouble();
            if (it->text() == it->data(kShownRole).toString()) {
                *v[k] = orig;                                    // unveraendert: genauer Wert, nicht der gerundete Text
            } else if (!parseCell(it->text(), *v[k])) {
                errors << QStringLiteral("Zeile %1: %2 ist keine Zahl („%3“).").arg(r + 1).arg(QLatin1String(names[k])).arg(it->text());
                it->setBackground(bad);
                ok = false;
            }
        }
        if (QTableWidgetItem* d = t->item(r, ColDesc))
            p.description = d->text();
        if (QTableWidgetItem* a = t->item(r, ColActive))
            p.active = a->checkState() == Qt::Checked;
        if (auto* combo = qobject_cast<QComboBox*>(t->cellWidget(r, ColRole)))
            p.role = combo->currentData().toInt() == 1 ? core::ControlRole::Check : core::ControlRole::Transformation;
        if (ok) {
            seen.insert(core::ControlPointManager::key(p.number));
            out.push_back(std::move(p));
        }
    }
    return out;
}

QString nextNumber(const std::vector<core::ControlPoint>& pts, QTableWidget* t)
{
    long long maxN = 0;
    QSet<QString> used;
    for (int r = 0; r < t->rowCount(); ++r)
        if (QTableWidgetItem* it = t->item(r, ColNumber))
            used.insert(core::ControlPointManager::key(it->text()));
    for (const auto& p : pts)
        used.insert(core::ControlPointManager::key(p.number));
    for (const QString& k : used) {
        bool ok = false;
        const long long n = k.toLongLong(&ok);
        if (ok)
            maxN = std::max(maxN, n);
    }
    QString cand = QString::number(maxN + 1);
    while (used.contains(cand.toLower()))
        cand = QString::number(cand.toLongLong() + 1);
    return cand;
}

bool writeFile(const QString& path, const std::vector<core::ControlPoint>& pts, char delim, QString& err)
{
    std::vector<cf::Point> fp;
    for (const auto& p : pts) {
        cf::Point f;
        f.number = p.number.toStdString();
        f.x = p.x; f.y = p.y; f.z = p.z;
        f.description = p.description.toStdString();
        fp.push_back(std::move(f));
    }
    const std::string text = cf::write(fp, delim, delim != ',', 4);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        err = QStringLiteral("Die Datei „%1“ lässt sich nicht schreiben.").arg(path);
        return false;
    }
    f.write("\xEF\xBB\xBF");                      // UTF-8-Kennung: Excel erkennt die Umlaute
    f.write(text.data(), static_cast<qint64>(text.size()));
    if (!f.commit()) {
        err = QStringLiteral("Die Datei „%1“ lässt sich nicht schreiben.").arg(path);
        return false;
    }
    return true;
}

}  // namespace

void editControlPoints(core::ApplicationContext& ctx)
{
    QWidget* parent = parentOf(ctx);
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Sollkoordinaten"));
    dlg.setProperty("helpTopic", QStringLiteral("sollkoordinaten"));         // F1 (Hilfe)
    dlg.resize(820, 520);
    auto* lay = new QVBoxLayout(&dlg);
    auto* hint = new QLabel(QStringLiteral("Passpunkte mit bekannten Koordinaten (Weltkoordinaten). Zellen lassen sich direkt ändern; die Nummer "
                                           "ist dieselbe wie bei den Zielen."));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: gray;"));
    lay->addWidget(hint);

    auto* table = new QTableWidget(0, ColCount);
    table->setHorizontalHeaderLabels({QStringLiteral("Nr"), QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z"),
                                      QStringLiteral("Beschreibung"), QStringLiteral("Aktiv"), QStringLiteral("Art")});
    table->horizontalHeader()->setStretchLastSection(false);
    table->horizontalHeader()->setSectionResizeMode(ColDesc, QHeaderView::Stretch);
    table->setColumnWidth(ColNumber, 90);
    for (int c : {ColX, ColY, ColZ})
        table->setColumnWidth(c, 120);
    table->setColumnWidth(ColActive, 55);
    table->setColumnWidth(ColRole, 150);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    lay->addWidget(table, 1);
    fillTable(table, ctx.controlPoints().points());

    auto* lblCount = new QLabel;
    auto updateCount = [&] { lblCount->setText(QStringLiteral("%1 Punkte").arg(table->rowCount())); };
    updateCount();

    auto* row = new QHBoxLayout;
    auto* bAdd = new QPushButton(QStringLiteral("Hinzufügen"));
    auto* bDel = new QPushButton(QStringLiteral("Löschen"));
    auto* bImp = new QPushButton(QStringLiteral("Einlesen …"));
    auto* bExp = new QPushButton(QStringLiteral("Ausgeben …"));
    bImp->setToolTip(QStringLiteral("Koordinatendatei einlesen. Änderungen in der Tabelle werden vorher übernommen."));
    bExp->setToolTip(QStringLiteral("Die Punkte der Tabelle als CSV-Datei schreiben"));
    row->addWidget(bAdd);
    row->addWidget(bDel);
    row->addSpacing(12);
    row->addWidget(bImp);
    row->addWidget(bExp);
    row->addStretch(1);
    row->addWidget(lblCount);
    lay->addLayout(row);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton* bOk = box->addButton(QStringLiteral("Übernehmen"), QDialogButtonBox::AcceptRole);
    bOk->setDefault(false);
    bOk->setAutoDefault(false);
    lay->addWidget(box);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    auto showErrors = [&](const QStringList& errors) {
        QStringList shown = errors.mid(0, 8);
        if (errors.size() > shown.size())
            shown << QStringLiteral("… und %1 weitere").arg(errors.size() - shown.size());
        QMessageBox::warning(&dlg, QStringLiteral("Sollkoordinaten"), shown.join(QLatin1Char('\n')));
    };
    // Tabelle pruefen und in den Bestand uebernehmen; false bei Fehlern (dann bleibt alles wie es war)
    auto apply = [&]() -> bool {
        QStringList errors;
        std::vector<core::ControlPoint> pts = readTable(table, errors);
        if (!errors.isEmpty()) {
            showErrors(errors);
            return false;
        }
        ctx.controlPoints().replaceAll(std::move(pts));
        return true;
    };
    QObject::connect(bOk, &QPushButton::clicked, &dlg, [&] {
        if (apply())
            dlg.accept();
    });
    QObject::connect(bAdd, &QPushButton::clicked, &dlg, [&] {
        QStringList ignored;
        const std::vector<core::ControlPoint> now = readTable(table, ignored);
        core::ControlPoint p;
        p.number = nextNumber(now, table);
        const int r = table->rowCount();
        table->setRowCount(r + 1);
        setRow(table, r, p);
        table->setCurrentCell(r, ColX);
        table->editItem(table->item(r, ColX));
        updateCount();
    });
    QObject::connect(bDel, &QPushButton::clicked, &dlg, [&] {
        QList<int> rows;
        for (const QModelIndex& i : table->selectionModel()->selectedRows())
            rows << i.row();
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        for (int r : rows)
            table->removeRow(r);
        updateCount();
    });
    QObject::connect(bImp, &QPushButton::clicked, &dlg, [&] {
        if (!apply())
            return;
        if (importControlPointsDialog(ctx)) {
            fillTable(table, ctx.controlPoints().points());
            updateCount();
        }
    });
    QObject::connect(bExp, &QPushButton::clicked, &dlg, [&] {
        QStringList errors;
        const std::vector<core::ControlPoint> pts = readTable(table, errors);
        if (!errors.isEmpty()) {
            showErrors(errors);
            return;
        }
        if (pts.empty()) {
            QMessageBox::information(&dlg, QStringLiteral("Sollkoordinaten"), QStringLiteral("Es gibt keine Punkte zum Ausgeben."));
            return;
        }
        const QString path = QFileDialog::getSaveFileName(&dlg, QStringLiteral("Sollkoordinaten ausgeben"), lastDir() + QStringLiteral("/sollkoordinaten.csv"),
                                                          QStringLiteral("CSV-Dateien (*.csv);;Textdateien (*.txt);;Alle Dateien (*)"));
        if (path.isEmpty())
            return;
        rememberDir(path);
        QString err;
        if (!writeFile(path, pts, ';', err))
            QMessageBox::warning(&dlg, QStringLiteral("Sollkoordinaten"), err);
        else
            ctx.log(QStringLiteral("%1 Sollkoordinaten ausgegeben: %2").arg(pts.size()).arg(path));
    });
    dlg.exec();
}

// ---- Befehle -----------------------------------------------------------------------------------------------------

void registerControlPointCommands(core::CommandRegistry& reg)
{
    using T = core::CommandParam::Type;
    using core::CommandArgs;
    const QString tab = QStringLiteral("register");
    const QString group = QStringLiteral("Sollkoordinaten");

    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.edit");
        c.title = QStringLiteral("Sollkoordinaten …");
        c.tooltip = QStringLiteral("Sollkoordinaten der Passpunkte ansehen, von Hand eingeben und ändern, aus Dateien einlesen");
        c.ribbonTab = tab; c.ribbonGroup = group; c.order = 60;
        c.menuPath = QStringLiteral("Registrieren/Sollkoordinaten …");
        c.aliases = {QStringLiteral("sollkoordinaten"), QStringLiteral("passpunkte")};
        c.execute = [](core::ApplicationContext& ctx) { editControlPoints(ctx); };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.points");
        c.title = QStringLiteral("Zielpunkte und Sollkoordinaten …");
        c.tooltip = QStringLiteral("Alle Zielpunkte mit Messung und Sollkoordinaten ansehen; je Punkt Art (Transformationspunkt oder nur Passpunkt) und Verwenden wählen");
        c.ribbonTab = tab; c.ribbonGroup = group; c.order = 59;
        c.menuPath = QStringLiteral("Registrieren/Zielpunkte und Sollkoordinaten …");
        c.aliases = {QStringLiteral("zielpunkte")};
        c.execute = [](core::ApplicationContext& ctx) { showPointsDialog(ctx); };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.import");
        c.title = QStringLiteral("Koordinaten einlesen …");
        c.tooltip = QStringLiteral("Koordinatendatei (Nr, X, Y, Z; CSV, TXT) als Sollkoordinaten einlesen");
        c.ribbonTab = tab; c.ribbonGroup = group; c.order = 61;
        c.menuPath = QStringLiteral("Registrieren/Koordinaten einlesen …");
        c.access = core::AccessLevel::Data;               // liest eine Datei des Rechners
        c.aliases = {QStringLiteral("koordinaten")};
        c.params = {{QStringLiteral("file"), T::Text, QStringLiteral("Pfad der Koordinatendatei"), true},
                    {QStringLiteral("mode"), T::Text, QStringLiteral("ergaenzen (Standard: neue ergänzen, gleiche Nummern überschreiben), neue (nur neue) oder ersetzen"), false},
                    {QStringLiteral("delimiter"), T::Text, QStringLiteral("Trennzeichen: auto (Standard), semikolon, tab, komma oder leerzeichen"), false},
                    {QStringLiteral("decimal"), T::Text, QStringLiteral("Dezimalzeichen: auto (Standard), komma oder punkt"), false},
                    {QStringLiteral("header"), T::Bool, QStringLiteral("erste Zeile ist eine Kopfzeile (Standard: automatisch)"), false}};
        c.execute = [](core::ApplicationContext& ctx) { importControlPointsDialog(ctx); };
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            const QString file = a.value(QStringLiteral("file")).toString();
            std::string text;
            QString err;
            if (!readTextFile(file, text, err))
                return err;
            bool ok = true;
            const auto mode = modeFromText(a.value(QStringLiteral("mode")).toString(), ok);
            if (!ok)
                return QStringLiteral("Modus „%1“ unbekannt (ergaenzen, neue, ersetzen).").arg(a.value(QStringLiteral("mode")).toString());
            char delim = 0;
            const QString d = a.value(QStringLiteral("delimiter")).toString().trimmed().toLower();
            if (!d.isEmpty() && d != QLatin1String("auto")) {
                if (d == QLatin1String("semikolon") || d == QLatin1String(";")) delim = ';';
                else if (d == QLatin1String("tab") || d == QLatin1String("tabulator")) delim = '\t';
                else if (d == QLatin1String("komma") || d == QLatin1String(",")) delim = ',';
                else if (d == QLatin1String("leerzeichen") || d == QLatin1String("space")) delim = ' ';
                else return QStringLiteral("Trennzeichen „%1“ unbekannt (auto, semikolon, tab, komma, leerzeichen).").arg(d);
            }
            cf::Table table = cf::parseTable(text, delim);
            if (table.rows.empty())
                return QStringLiteral("Die Datei enthält keine Zeilen.");
            if (a.contains(QStringLiteral("header")))
                table.headerRows = a.value(QStringLiteral("header")).toBool() ? 1 : 0;
            cf::Mapping map = cf::guessMapping(table);
            const QString dec = a.value(QStringLiteral("decimal")).toString().trimmed().toLower();
            if (dec == QLatin1String("komma") || dec == QLatin1String(","))
                map.decimalComma = true;
            else if (dec == QLatin1String("punkt") || dec == QLatin1String("."))
                map.decimalComma = false;
            else if (!dec.isEmpty() && dec != QLatin1String("auto"))
                return QStringLiteral("Dezimalzeichen „%1“ unbekannt (auto, komma, punkt).").arg(dec);
            if (!map.valid())
                return QStringLiteral("Die Spalten für X, Y und Z wurden nicht erkannt. Bitte Befehl „control.import“ ohne Parameter benutzen und im Fenster zuordnen.");
            const cf::ReadResult res = cf::extract(table, map);
            if (res.points.empty())
                return res.warnings.empty() ? QStringLiteral("Die Datei enthält keine Punkte.") : QString::fromStdString(res.warnings.front());
            logImport(ctx, ctx.controlPoints().importPoints(res.points, mode), res.skipped);
            for (size_t i = 0; i < res.warnings.size() && i < 5; ++i)
                ctx.log(QString::fromStdString(res.warnings[i]));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.export");
        c.title = QStringLiteral("Sollkoordinaten ausgeben …");
        c.tooltip = QStringLiteral("Die Sollkoordinaten als CSV-Datei schreiben");
        c.ribbonTab = tab; c.ribbonGroup = group; c.order = 62;
        c.menuPath = QStringLiteral("Registrieren/Sollkoordinaten ausgeben …");
        c.access = core::AccessLevel::Data;               // schreibt eine Datei des Rechners
        c.params = {{QStringLiteral("file"), T::Text, QStringLiteral("Zieldatei (.csv)"), false},
                    {QStringLiteral("delimiter"), T::Text, QStringLiteral("semikolon (Standard, Dezimalkomma), tab oder komma (Dezimalpunkt)"), false}};
        c.isEnabled = [](const core::ApplicationContext& ctx) { return ctx.controlPoints().count() > 0; };
        auto run = [](core::ApplicationContext& ctx, QString file, const QString& delimText, bool interactive) -> QString {
            char delim = ';';
            const QString d = delimText.trimmed().toLower();
            if (d == QLatin1String("tab") || d == QLatin1String("tabulator")) delim = '\t';
            else if (d == QLatin1String("komma") || d == QLatin1String(",")) delim = ',';
            else if (!d.isEmpty() && d != QLatin1String("semikolon") && d != QLatin1String(";"))
                return QStringLiteral("Trennzeichen „%1“ unbekannt (semikolon, tab, komma).").arg(d);
            if (ctx.controlPoints().count() == 0)
                return QStringLiteral("Es gibt keine Sollkoordinaten.");
            if (file.isEmpty() && interactive)
                file = QFileDialog::getSaveFileName(parentOf(ctx), QStringLiteral("Sollkoordinaten ausgeben"), lastDir() + QStringLiteral("/sollkoordinaten.csv"),
                                                    QStringLiteral("CSV-Dateien (*.csv);;Textdateien (*.txt);;Alle Dateien (*)"));
            if (file.isEmpty())
                return interactive ? QString() : QStringLiteral("Bitte eine Zieldatei angeben (file=…).");
            rememberDir(file);
            QString err;
            if (!writeFile(file, ctx.controlPoints().points(), delim, err))
                return err;
            ctx.log(QStringLiteral("%1 Sollkoordinaten ausgegeben: %2").arg(ctx.controlPoints().count()).arg(file));
            return {};
        };
        c.execute = [run](core::ApplicationContext& ctx) {
            const QString err = run(ctx, {}, {}, true);
            if (!err.isEmpty())
                QMessageBox::warning(parentOf(ctx), QStringLiteral("Sollkoordinaten"), err);
        };
        c.executeArgs = [run](core::ApplicationContext& ctx, const CommandArgs& a) {
            return run(ctx, a.value(QStringLiteral("file")).toString(), a.value(QStringLiteral("delimiter")).toString(), false);
        };
        reg.registerCommand(std::move(c));
    }
    {   // Befehlszeile: Punkt anlegen oder Sollkoordinaten aendern
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.add");
        c.title = QStringLiteral("Sollpunkt setzen");
        c.tooltip = QStringLiteral("Passpunkt mit Sollkoordinaten anlegen; gibt es die Nummer schon, werden die Koordinaten geändert");
        c.aliases = {QStringLiteral("sollpunkt")};
        c.aiCallable = true;
        c.params = {{QStringLiteral("number"), T::Text, QStringLiteral("Punktnummer"), true},
                    {QStringLiteral("x"), T::Number, QStringLiteral("X (Rechtswert / Ost)"), true},
                    {QStringLiteral("y"), T::Number, QStringLiteral("Y (Hochwert / Nord)"), true},
                    {QStringLiteral("z"), T::Number, QStringLiteral("Z (Höhe)"), true},
                    {QStringLiteral("description"), T::Text, QStringLiteral("Beschreibung (optional)"), false}};
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            core::ControlPoint p;
            p.number = a.value(QStringLiteral("number")).toString().trimmed();
            if (p.number.isEmpty())
                return QStringLiteral("Die Punktnummer fehlt.");
            p.x = a.value(QStringLiteral("x")).toDouble();
            p.y = a.value(QStringLiteral("y")).toDouble();
            p.z = a.value(QStringLiteral("z")).toDouble();
            const core::ControlPoint* old = ctx.controlPoints().find(p.number);
            p.description = a.contains(QStringLiteral("description")) ? a.value(QStringLiteral("description")).toString() : (old ? old->description : QString());
            if (old) {
                p.active = old->active;
                p.role = old->role;
            }
            const bool isNew = ctx.controlPoints().upsert(p);
            ctx.log(isNew ? QStringLiteral("Sollpunkt %1 angelegt.").arg(p.number) : QStringLiteral("Sollkoordinaten von %1 geändert.").arg(p.number));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {   // Standardabweichung eines Zielpunkts (Gewichtung bei der Registrierung)
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.sigma");
        c.title = QStringLiteral("Standardabweichung setzen");
        c.tooltip = QStringLiteral("Standardabweichung eines Zielpunkts in mm für die Gewichtung bei der Registrierung; 0 = Standardwert");
        c.aliases = {QStringLiteral("sigma")};
        c.aiCallable = true;
        c.params = {{QStringLiteral("number"), T::Text, QStringLiteral("Punktnummer"), true},
                    {QStringLiteral("sigma"), T::Number, QStringLiteral("Standardabweichung in mm (0 = Standardwert 1 mm)"), true}};
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            const QString n = a.value(QStringLiteral("number")).toString().trimmed();
            if (n.isEmpty())
                return QStringLiteral("Die Punktnummer fehlt.");
            const double sigma = a.value(QStringLiteral("sigma")).toDouble();
            if (sigma < 0.0)
                return QStringLiteral("Die Standardabweichung darf nicht negativ sein.");
            ctx.controlPoints().setSigmaMm(n, sigma);
            ctx.log(sigma > 0.0 ? QStringLiteral("Standardabweichung von %1: %2 mm.").arg(n).arg(sigma, 0, 'g', 6)
                                : QStringLiteral("Standardabweichung von %1 zurückgesetzt (Standardwert).").arg(n));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.remove");
        c.title = QStringLiteral("Sollpunkt löschen");
        c.tooltip = QStringLiteral("Passpunkt mit Sollkoordinaten löschen; „alle“ löscht alle");
        c.aliases = {QStringLiteral("sollpunktloeschen")};
        c.aiCallable = true;
        c.params = {{QStringLiteral("number"), T::Text, QStringLiteral("Punktnummer oder „alle“"), true}};
        c.executeArgs = [](core::ApplicationContext& ctx, const CommandArgs& a) -> QString {
            const QString n = a.value(QStringLiteral("number")).toString().trimmed();
            if (n.compare(QStringLiteral("alle"), Qt::CaseInsensitive) == 0) {
                const int cnt = ctx.controlPoints().count();
                ctx.controlPoints().clear();
                ctx.log(QStringLiteral("%1 Sollpunkte gelöscht.").arg(cnt));
                return {};
            }
            if (!ctx.controlPoints().remove(n))
                return QStringLiteral("Der Sollpunkt „%1“ ist nicht vorhanden.").arg(n);
            ctx.log(QStringLiteral("Sollpunkt %1 gelöscht.").arg(n));
            return {};
        };
        reg.registerCommand(std::move(c));
    }
    {
        core::CommandDescriptor c;
        c.id = QStringLiteral("control.list");
        c.title = QStringLiteral("Sollpunkte auflisten");
        c.tooltip = QStringLiteral("Schreibt die Sollkoordinaten ins Protokoll");
        c.aliases = {QStringLiteral("sollpunkte")};
        c.aiCallable = true;
        c.access = core::AccessLevel::Data;
        c.execute = [](core::ApplicationContext& ctx) {
            if (ctx.controlPoints().count() == 0) {
                ctx.log(QStringLiteral("Es gibt keine Sollkoordinaten."));
                return;
            }
            ctx.log(QStringLiteral("%1 Sollpunkte:").arg(ctx.controlPoints().count()));
            for (const core::ControlPoint& p : ctx.controlPoints().points())
                ctx.log(QStringLiteral("  %1: X %2  Y %3  Z %4%5%6")
                            .arg(p.number, fmt(p.x), fmt(p.y), fmt(p.z), p.description.isEmpty() ? QString() : QStringLiteral("  ") + p.description,
                                 p.active ? QString() : QStringLiteral("  (nicht aktiv)")));
        };
        c.executeArgs = [exec = c.execute](core::ApplicationContext& ctx, const CommandArgs&) -> QString {
            exec(ctx);
            return {};
        };
        reg.registerCommand(std::move(c));
    }
}

}  // namespace pfreg
