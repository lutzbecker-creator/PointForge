#include "PointTable.h"
#include "ControlPointDialogs.h"
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVariant>
#include <QVBoxLayout>

using namespace pc;

namespace pfreg {

namespace {

enum Col {
    ColNumber = 0, ColScans, ColRole, ColUse, ColSigma, ColDx, ColDy, ColDz, ColRest, ColSdX, ColSdY, ColSdZ, ColSd3,
    ColSx, ColSy, ColSz, ColMx, ColMy, ColMz, ColHint, ColCount
};
constexpr int kHasSollRole = Qt::UserRole;        // bool an der Nummernzelle: Zeile hat Sollkoordinaten
constexpr int kHasScansRole = Qt::UserRole + 1;   // bool: mindestens ein Ziel
constexpr int kShownRole = Qt::UserRole + 2;      // QString: zuletzt gueltiger Text der Sigma-Zelle

QString coord(double v)
{
    QLocale loc;
    loc.setNumberOptions(QLocale::OmitGroupSeparator);
    return loc.toString(v, 'f', 3);
}

QString sigmaText(double mm)
{
    QLocale loc;
    loc.setNumberOptions(QLocale::OmitGroupSeparator);
    QString s = loc.toString(mm, 'f', 2);
    // ueberfluessige Nullen weg: 2,50 -> 2,5; 3,00 -> 3
    const QString dec = loc.decimalPoint();
    if (s.contains(dec)) {
        while (s.endsWith(QLatin1Char('0')))
            s.chop(1);
        if (s.endsWith(dec))
            s.chop(1);
    }
    return s;
}

bool parseNumber(const QString& text, double& v)
{
    bool ok = false;
    v = QLocale().toDouble(text, &ok);
    if (!ok)
        v = QString(text).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
    return ok;
}

QString mmText(double meters)
{
    QLocale loc;
    loc.setNumberOptions(QLocale::OmitGroupSeparator);
    return loc.toString(meters * 1000.0, 'f', 1);
}

QTableWidgetItem* textItem(const QString& text, bool right = false, bool bold = false)
{
    auto* it = new QTableWidgetItem(text);
    it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    if (right)
        it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    if (bold) {
        QFont f = it->font();
        f.setBold(true);
        it->setFont(f);
    }
    return it;
}

QString hintFor(const PointRow& r)
{
    QStringList h;
    if (!r.use)
        h << QStringLiteral("nicht verwendet");
    if (r.scans == 0)
        h << QStringLiteral("Sollpunkt ohne Ziel");
    else if (r.scans == 1 && !r.hasSoll)
        h << QStringLiteral("nur in einem Scan");
    if (r.computed && r.scanNotComputed)
        h << QStringLiteral("Scan nicht berechnet (Restfehler für die unveränderte Lage)");
    if (r.rejected > 0)
        h << QStringLiteral("Ausreißer");
    if (r.computed && r.asCheck)
        h << QStringLiteral("Kontrolle");
    return h.join(QStringLiteral(", "));
}

}  // namespace

void setupPointTable(QTableWidget* t, std::function<void()> onEdited)
{
    t->clear();
    t->setColumnCount(ColCount);
    t->setHorizontalHeaderLabels({QStringLiteral("Nr"), QStringLiteral("Scans"), QStringLiteral("Art"), QStringLiteral("Verwenden"),
                                  QStringLiteral("σ Eingabe mm"), QStringLiteral("dX mm"), QStringLiteral("dY mm"), QStringLiteral("dZ mm"),
                                  QStringLiteral("Rest mm"), QStringLiteral("sX mm"), QStringLiteral("sY mm"), QStringLiteral("sZ mm"),
                                  QStringLiteral("s 3D mm"), QStringLiteral("Soll X"), QStringLiteral("Soll Y"), QStringLiteral("Soll Z"),
                                  QStringLiteral("Messung X"), QStringLiteral("Messung Y"), QStringLiteral("Messung Z"), QStringLiteral("Hinweis")});
    const char* tips[ColCount] = {
        "Punktnummer", "In wie vielen Scans der Zielpunkt gefunden wurde",
        "Transformationspunkt: geht in die Berechnung ein. Nur Passpunkt: geht nicht ein, der Restfehler gegen die Sollkoordinaten wird nur gezeigt.",
        "Haken: Punkt wird bei der Registrierung verwendet",
        "Vorgegebene Standardabweichung des Punkts in Millimetern (Doppelklick zum Eingeben). Gewicht = 1 / σ²: Punkte mit größerem σ haben weniger Einfluss. Leer = Standardwert (1 mm); es zählt nur das Verhältnis der Werte.",
        "Restfehler nach der Registrierung: Lage nachher minus Sollkoordinaten (nach einer Vorschau)", "", "",
        "Dreidimensionaler Restfehler. Ohne Sollkoordinaten: größter Abstand einer Beobachtung zum Mittel der Scans.",
        "Berechnete Standardabweichung der Lage des Punkts in den Scans (nach der Registrierung), Richtung X. Ab 2 Scans.", "Wie sX, Richtung Y.", "Wie sX, Richtung Z (Höhe).",
        "Standardabweichung gesamt (Wurzel aus sX² + sY² + sZ²).",
        "Sollkoordinaten (bekannte Koordinaten des Passpunkts)", "", "",
        "Messung: Mittel der Lage des Zielpunkts in den Scans (aktuelle Registrierung)", "", "", ""};
    for (int c = 0; c < ColCount; ++c)
        if (t->horizontalHeaderItem(c) && tips[c][0])
            t->horizontalHeaderItem(c)->setToolTip(QString::fromUtf8(tips[c]));
    t->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);      // nur die Spalte "σ mm" ist bearbeitbar
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::ExtendedSelection);
    t->verticalHeader()->setDefaultSectionSize(24);
    t->horizontalHeader()->setStretchLastSection(true);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    const int widths[ColCount] = {50, 45, 130, 66, 78, 60, 60, 56, 62, 56, 56, 56, 62, 72, 72, 62, 72, 72, 62, 150};
    for (int c = 0; c < ColCount; ++c)
        t->setColumnWidth(c, widths[c]);
    // Aenderung am Haken: Zeile abdunkeln und melden
    auto* cb = new std::function<void()>(std::move(onEdited));
    t->setProperty("pfOnEdited", QVariant::fromValue(reinterpret_cast<quintptr>(cb)));
    QObject::connect(t, &QObject::destroyed, t, [cb] { delete cb; });
    QObject::connect(t, &QTableWidget::itemChanged, t, [t, cb](QTableWidgetItem* it) {
        if (it->column() == ColSigma) {                     // Standardabweichung eingegeben: pruefen, sauber anzeigen, melden
            const QSignalBlocker b(t);
            const QString text = it->text().trimmed();
            double v = 0;
            if (text.isEmpty() || text == QLatin1String("–")) {
                it->setText(QString());
            } else if (parseNumber(text, v) && v > 0.0) {
                it->setText(sigmaText(v));
            } else {
                it->setText(it->data(kShownRole).toString());      // ungueltig: alten Wert zurueck
                return;
            }
            it->setData(kShownRole, it->text());
            if (*cb)
                (*cb)();
            return;
        }
        if (it->column() != ColUse)
            return;
        const int row = it->row();
        const bool use = it->checkState() == Qt::Checked;
        for (int c = 0; c < ColCount; ++c)
            if (QTableWidgetItem* x = t->item(row, c))
                x->setForeground(use ? QBrush() : QBrush(QColor(140, 140, 140)));
        if (*cb)
            (*cb)();
    });
}

void fillPointTable(QTableWidget* t, const std::vector<PointRow>& rows)
{
    const QSignalBlocker block(t);
    t->setRowCount(0);
    t->setRowCount(static_cast<int>(rows.size()));
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const PointRow& r = rows[static_cast<size_t>(i)];
        QTableWidgetItem* nr = textItem(r.number, false, true);
        nr->setData(kHasSollRole, r.hasSoll);
        nr->setData(kHasScansRole, r.scans > 0);
        if (!r.description.isEmpty())
            nr->setToolTip(r.description);
        t->setItem(i, ColNumber, nr);
        t->setItem(i, ColScans, textItem(QString::number(r.scans), true));
        t->setItem(i, ColMx, textItem(r.hasMeasured ? coord(r.mx) : QStringLiteral("–"), true));
        t->setItem(i, ColMy, textItem(r.hasMeasured ? coord(r.my) : QStringLiteral("–"), true));
        t->setItem(i, ColMz, textItem(r.hasMeasured ? coord(r.mz) : QStringLiteral("–"), true));
        t->setItem(i, ColSx, textItem(r.hasSoll ? coord(r.sx) : QStringLiteral("–"), true));
        t->setItem(i, ColSy, textItem(r.hasSoll ? coord(r.sy) : QStringLiteral("–"), true));
        t->setItem(i, ColSz, textItem(r.hasSoll ? coord(r.sz) : QStringLiteral("–"), true));
        if (r.hasSoll) {
            auto* combo = new QComboBox;
            combo->addItem(QStringLiteral("Transformationspunkt"), 0);
            combo->addItem(QStringLiteral("Nur Passpunkt"), 1);
            combo->setCurrentIndex(r.role == core::ControlRole::Check ? 1 : 0);
            combo->setToolTip(QStringLiteral("Transformationspunkt: geht in die Berechnung ein. Nur Passpunkt: Kontrolle, der Restfehler wird nur gezeigt."));
            t->setCellWidget(i, ColRole, combo);
            QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), t, [t](int) {
                // Ergebnisse sind nicht mehr aktuell
                const auto* cb = reinterpret_cast<const std::function<void()>*>(t->property("pfOnEdited").value<quintptr>());
                if (cb && *cb)
                    (*cb)();
            });
        } else {
            t->setItem(i, ColRole, textItem(QStringLiteral("ohne Sollkoordinaten")));
        }
        auto* use = new QTableWidgetItem;
        use->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        use->setCheckState(r.use ? Qt::Checked : Qt::Unchecked);
        use->setTextAlignment(Qt::AlignCenter);
        t->setItem(i, ColUse, use);
        auto* sg = new QTableWidgetItem(r.sigmaMm > 0 ? sigmaText(r.sigmaMm) : QString());
        sg->setFlags(Qt::ItemIsEnabled | Qt::ItemIsEditable | Qt::ItemIsSelectable);
        sg->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sg->setData(kShownRole, sg->text());
        sg->setToolTip(QStringLiteral("Standardabweichung in mm (leer = Standard %1 mm)").arg(core::ControlPointManager::kDefaultSigmaMm, 0, 'f', 1));
        t->setItem(i, ColSigma, sg);
        if (r.computed && r.hasVector) {
            t->setItem(i, ColDx, textItem(mmText(r.dx), true));
            t->setItem(i, ColDy, textItem(mmText(r.dy), true));
            t->setItem(i, ColDz, textItem(mmText(r.dz), true));
            t->setItem(i, ColRest, textItem(mmText(r.dist3()), true, true));
        } else {
            t->setItem(i, ColDx, textItem(QString(), true));
            t->setItem(i, ColDy, textItem(QString(), true));
            t->setItem(i, ColDz, textItem(QString(), true));
            t->setItem(i, ColRest, textItem(r.computed && r.hasMax && r.use ? mmText(r.maxM) : QString(), true));
        }
        for (int c : {static_cast<int>(ColSdX), static_cast<int>(ColSdY), static_cast<int>(ColSdZ), static_cast<int>(ColSd3)}) {
            const double v = c == ColSdX ? r.sdx : c == ColSdY ? r.sdy : c == ColSdZ ? r.sdz : r.sd3;
            t->setItem(i, c, textItem(r.computed && r.hasSd ? mmText(v) : QString(), true, c == ColSd3));
        }
        t->setItem(i, ColHint, textItem(hintFor(r)));
        for (int c = 0; c < ColCount; ++c) {
            QTableWidgetItem* x = t->item(i, c);
            if (!x)
                continue;
            if (!r.use)
                x->setForeground(QBrush(QColor(140, 140, 140)));
            if (r.rejected > 0)
                x->setBackground(QBrush(QColor(255, 224, 224)));
        }
    }
}

void commitPointTable(core::ApplicationContext& ctx, QTableWidget* t)
{
    for (int i = 0; i < t->rowCount(); ++i) {
        QTableWidgetItem* nr = t->item(i, ColNumber);
        QTableWidgetItem* use = t->item(i, ColUse);
        if (!nr || !use)
            continue;
        const bool on = use->checkState() == Qt::Checked;
        if (QTableWidgetItem* sg = t->item(i, ColSigma)) {
            double v = 0;
            const QString text = sg->text().trimmed();
            ctx.controlPoints().setSigmaMm(nr->text(), !text.isEmpty() && parseNumber(text, v) && v > 0.0 ? v : 0.0);
        }
        if (nr->data(kHasSollRole).toBool()) {
            ctx.controlPoints().setActive(nr->text(), on);
            if (auto* combo = qobject_cast<QComboBox*>(t->cellWidget(i, ColRole)))
                ctx.controlPoints().setRole(nr->text(), combo->currentData().toInt() == 1 ? core::ControlRole::Check : core::ControlRole::Transformation);
        } else {
            ctx.controlPoints().setExcluded(nr->text(), !on);
        }
    }
}

void showPointsDialog(core::ApplicationContext& ctx)
{
    QWidget* parent = ctx.windowHost() ? ctx.windowHost()->dialogParent() : nullptr;
    QDialog dlg(parent);
    dlg.setWindowTitle(QStringLiteral("Zielpunkte und Sollkoordinaten"));
    dlg.setProperty("helpTopic", QStringLiteral("sollkoordinaten"));
    dlg.resize(1100, 520);
    auto* lay = new QVBoxLayout(&dlg);
    auto* hint = new QLabel(QStringLiteral(
        "Alle Zielpunkte des Projekts mit ihrer Messung und, wenn vorhanden, den Sollkoordinaten. "
        "<b>Transformationspunkt</b>: geht in die Berechnung der Registrierung ein. <b>Nur Passpunkt</b>: dient der Kontrolle, "
        "der Restfehler gegen die Sollkoordinaten wird nur gezeigt. Ohne Haken bei <b>Verwenden</b> bleibt der Punkt außen vor."));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: gray;"));
    lay->addWidget(hint);
    auto* table = new QTableWidget;
    setupPointTable(table);
    lay->addWidget(table, 1);
    auto* lblCount = new QLabel;
    auto reload = [&] {
        const std::vector<PointRow> rows = collectPointRows(ctx);
        fillPointTable(table, rows);
        int withSoll = 0;
        for (const PointRow& r : rows)
            withSoll += r.hasSoll;
        lblCount->setText(QStringLiteral("%1 Zielpunkte, davon %2 mit Sollkoordinaten").arg(rows.size()).arg(withSoll));
    };
    reload();
    auto* row = new QHBoxLayout;
    auto* bEdit = new QPushButton(QStringLiteral("Sollkoordinaten bearbeiten …"));
    bEdit->setToolTip(QStringLiteral("Sollkoordinaten von Hand eingeben, ändern oder aus einer Datei einlesen"));
    row->addWidget(bEdit);
    row->addStretch(1);
    row->addWidget(lblCount);
    lay->addLayout(row);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton* bOk = box->addButton(QStringLiteral("Übernehmen"), QDialogButtonBox::AcceptRole);
    bOk->setAutoDefault(false);
    lay->addWidget(box);
    QObject::connect(box, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(box, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(bEdit, &QPushButton::clicked, &dlg, [&] {
        commitPointTable(ctx, table);             // eigene Aenderungen nicht verlieren
        editControlPoints(ctx);
        reload();
    });
    if (dlg.exec() == QDialog::Accepted)
        commitPointTable(ctx, table);
}

}  // namespace pfreg
