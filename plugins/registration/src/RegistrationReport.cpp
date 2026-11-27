#include "RegistrationReport.h"
#include <QBuffer>
#include <cmath>
#include <QDateTime>
#include <QLocale>
#include <QMarginsF>
#include <QPageLayout>
#include <QPageSize>
#include <QImage>
#include <QPdfWriter>
#include <QUrl>
#include <QList>
#include <QPair>
#include <QTextDocument>

using namespace pc;

namespace pfreg {

namespace {

QString esc(const QString& s) { return s.toHtmlEscaped(); }

QString num(double v, int decimals)
{
    QLocale loc(QLocale::German);
    loc.setNumberOptions(QLocale::OmitGroupSeparator);
    return loc.toString(v, 'f', decimals);
}

QString mm(double meters) { return num(meters * 1000.0, 1); }

QString cell(const QString& text, bool right = false, bool bold = false, const QString& bg = {})
{
    QString style;
    if (right)
        style += QStringLiteral("text-align:right;");
    if (!bg.isEmpty())
        style += QStringLiteral("background-color:%1;").arg(bg);
    QString t = esc(text);
    if (bold)
        t = QStringLiteral("<b>%1</b>").arg(t);
    return QStringLiteral("<td style=\"%1\">%2</td>").arg(style, t);
}

QString head(const QStringList& names)
{
    QString h = QStringLiteral("<tr>");
    for (const QString& n : names)
        h += QStringLiteral("<th style=\"background-color:#dde3ea;\">%1</th>").arg(esc(n));
    return h + QStringLiteral("</tr>");
}

const char* kTable = "<table border=\"1\" cellspacing=\"0\" cellpadding=\"3\" width=\"100%\" style=\"border-collapse:collapse;\">";

}  // namespace

QByteArray buildRegistrationPdf(const core::ApplicationContext& ctx, const ReportInput& in)
{
    const bool gon = ctx.settings().intValue(QStringLiteral("registration/angleUnit")) != 1;
    const QString angleUnit = gon ? QStringLiteral("gon") : QStringLiteral("°");
    const double angleFactor = gon ? 200.0 / 180.0 : 1.0;
    const QDateTime now = QDateTime::currentDateTime();

    QString h;
    h += QStringLiteral("<h1 style=\"margin-bottom:2px;\">%1</h1>").arg(esc(in.title));
    h += QStringLiteral("<p style=\"color:#555;\">%1</p>").arg(esc(QStringLiteral("Erstellt am %1 mit PointForge").arg(now.toString(QStringLiteral("dd.MM.yyyy HH:mm")))));

    // Projekt und Verfahren
    h += QStringLiteral("<h2>Projekt und Verfahren</h2>");
    h += QString::fromLatin1(kTable);
    h += QStringLiteral("<tr><td width=\"22%\"><b>Projekt</b></td><td>%1</td></tr>").arg(esc(ctx.project().name.isEmpty() ? QStringLiteral("(ohne Namen)") : ctx.project().name));
    h += QStringLiteral("<tr><td><b>Koordinatensystem</b></td><td>%1</td></tr>")
             .arg(esc(ctx.project().coordinateSystem.isEmpty() ? QStringLiteral("nicht angegeben") : ctx.project().coordinateSystem));
    h += QStringLiteral("<tr><td><b>Verfahren</b></td><td>%1</td></tr>").arg(esc(in.method));
    for (const QString& p : in.parameters)
        h += QStringLiteral("<tr><td></td><td>%1</td></tr>").arg(esc(p));
    h += QStringLiteral("</table>");

    // Ergebnis ueber Zielpunkte
    if (in.target) {
        const TargetFit& F = *in.target;
        h += QStringLiteral("<h2>Ergebnis der Zielpunkt-Ausgleichung</h2>");
        h += QString::fromLatin1(kTable);
        h += QStringLiteral("<tr><td width=\"40%\">Bewegliche Scans / festgehaltene oder nicht gewählte</td><td>%1 / %2</td></tr>").arg(F.movable).arg(F.held);
        h += QStringLiteral("<tr><td>Zielpunkte / benutzte Beobachtungen / ausgeschlossen (Ausreißer)</td><td>%1 / %2 / %3</td></tr>")
                 .arg(F.usedPoints).arg(F.usedObservations).arg(F.rejected);
        h += QStringLiteral("<tr><td>Restfehler der Zielpunkte untereinander</td><td>%1 mm</td></tr>").arg(mm(F.rmsM));
        if (F.useSoll) {
            h += QStringLiteral("<tr><td>Sollkoordinaten</td><td>%1 Transformationspunkte, %2 nur Passpunkte (Kontrolle)</td></tr>")
                     .arg(F.sollTransformation).arg(F.sollCheck);
            if (F.statTransformation.observations > 0)
                h += QStringLiteral("<tr><td>Transformationspunkte gegen Soll</td><td>%1</td></tr>")
                         .arg(formatGroupStats(F.statTransformation, true));
            if (F.statCheck.observations > 0)
                h += QStringLiteral("<tr><td>Passpunkte (Kontrolle) gegen Soll</td><td>%1</td></tr>")
                         .arg(formatGroupStats(F.statCheck, true));
        }
        if (F.blockApplied)
            h += QStringLiteral("<tr><td>Ausrichtung als Block</td><td>Die Scans lassen sich einzeln nicht berechnen (je Scan zu wenige Zielpunkte). Alle Scans wurden als starrer Block "
                                "auf die Sollkoordinaten ausgerichtet: %1 Zielpunkte, Verschiebung %2 m, Drehung %3°</td></tr>")
                     .arg(F.blockPoints).arg(F.blockShiftM, 0, 'f', 3).arg(F.blockAngleDeg, 0, 'f', 3);
        {
            int withSigma = 0;
            for (const PointRow& r : F.rows)
                withSigma += r.sigmaMm > 0 ? 1 : 0;
            h += QStringLiteral("<tr><td>Gewichtung</td><td>Gewicht = 1 / σ² je Zielpunkt (%1 Punkte mit eigener Standardabweichung, die übrigen mit dem Standardwert %2 mm)</td></tr>")
                     .arg(withSigma).arg(num(core::ControlPointManager::kDefaultSigmaMm, 1));
        }
        if (F.toleranceM > 0)
            h += QStringLiteral("<tr><td>Ausreißer-Grenze</td><td>%1 mm</td></tr>").arg(mm(F.toleranceM));
        h += QStringLiteral("</table>");

        // Passpunkte
        h += QStringLiteral("<h2>Zielpunkte und Passpunkte</h2>");
        h += QStringLiteral("<p style=\"color:#555;\">Koordinaten in Projektkoordinaten, Meter; Restfehler in Millimetern (nachher minus Soll). "
                            "Ohne Sollkoordinaten ist der Restfehler der größte Abstand einer Beobachtung zum Mittel der Scans.</p>");
        h += QString::fromLatin1(kTable);
        h += head({QStringLiteral("Nr"), QStringLiteral("Scans"), QStringLiteral("Art"), QStringLiteral("Soll X"), QStringLiteral("Soll Y"),
                   QStringLiteral("Soll Z"), QStringLiteral("σ Eingabe mm"), QStringLiteral("Ist X (nachher)"), QStringLiteral("Ist Y"), QStringLiteral("Ist Z"),
                   QStringLiteral("dX mm"), QStringLiteral("dY mm"), QStringLiteral("dZ mm"), QStringLiteral("3D mm"), QStringLiteral("sX mm"), QStringLiteral("sY mm"), QStringLiteral("sZ mm"), QStringLiteral("s 3D mm"), QStringLiteral("Hinweis")});
        for (const PointRow& r : F.rows) {
            QString art, hint;
            if (!r.use)
                hint = QStringLiteral("nicht verwendet");
            if (r.hasSoll && F.useSoll)
                art = r.role == core::ControlRole::Check ? QStringLiteral("Passpunkt") : QStringLiteral("Transformation");
            else if (r.hasSoll)
                art = QStringLiteral("(Soll nicht verwendet)");
            else
                art = QStringLiteral("ohne Soll");
            if (r.scans == 0 && hint.isEmpty())
                hint = QStringLiteral("kein Ziel gefunden");
            if (r.rejected > 0)
                hint += (hint.isEmpty() ? QString() : QStringLiteral(", ")) + QStringLiteral("Ausreißer");
            const bool dim = !r.use;
            const QString bg = dim ? QStringLiteral("#f0f0f0") : (r.rejected > 0 ? QStringLiteral("#ffe0e0") : QString());
            h += QStringLiteral("<tr>");
            h += cell(r.number, false, true, bg);
            h += cell(QString::number(r.scans), true, false, bg);
            h += cell(art, false, false, bg);
            h += cell(r.hasSoll ? num(r.sx, 3) : QStringLiteral("–"), true, false, bg);
            h += cell(r.hasSoll ? num(r.sy, 3) : QStringLiteral("–"), true, false, bg);
            h += cell(r.hasSoll ? num(r.sz, 3) : QStringLiteral("–"), true, false, bg);
            h += cell(r.sigmaMm > 0 ? num(r.sigmaMm, 1) : QStringLiteral("Standard"), true, false, bg);
            h += cell(r.hasAfter ? num(r.ax, 3) : QStringLiteral("–"), true, false, bg);
            h += cell(r.hasAfter ? num(r.ay, 3) : QStringLiteral("–"), true, false, bg);
            h += cell(r.hasAfter ? num(r.az, 3) : QStringLiteral("–"), true, false, bg);
            if (r.hasVector) {
                h += cell(mm(r.dx), true, false, bg) + cell(mm(r.dy), true, false, bg) + cell(mm(r.dz), true, false, bg) +
                     cell(mm(r.dist3()), true, true, bg);
            } else {
                h += cell(QStringLiteral("–"), true, false, bg) + cell(QStringLiteral("–"), true, false, bg) +
                     cell(QStringLiteral("–"), true, false, bg) +
                     cell(r.hasMax && r.use ? mm(r.maxM) : QStringLiteral("–"), true, false, bg);
            }
            h += cell(r.hasSd ? mm(r.sdx) : QStringLiteral("–"), true, false, bg) + cell(r.hasSd ? mm(r.sdy) : QStringLiteral("–"), true, false, bg) +
                 cell(r.hasSd ? mm(r.sdz) : QStringLiteral("–"), true, false, bg) + cell(r.hasSd ? mm(r.sd3) : QStringLiteral("–"), true, true, bg);
            h += cell(hint, false, false, bg);
            h += QStringLiteral("</tr>");
        }
        h += QStringLiteral("</table>");
        h += QStringLiteral("<p style=\"color:#555;\">sX, sY, sZ: berechnete Standardabweichung der Lage des Punkts in den einzelnen Scans nach der Registrierung (ab 2 Scans), "
                            "s 3D gesamt. σ Eingabe ist die vorgegebene Standardabweichung für die Gewichtung.</p>");
    }

    // Scans
    if (!in.poses.empty()) {
        h += QStringLiteral("<h2>Scans: Lage der Standpunkte</h2>");
        h += QStringLiteral("<p style=\"color:#555;\">Standpunkt = Ursprung des Scans in Projektkoordinaten, Meter. Verschiebung des Standpunkts in Zentimetern, Drehung der Zusatzbewegung in %1.</p>")
                 .arg(esc(angleUnit));
        h += QString::fromLatin1(kTable);
        h += head({QStringLiteral("Scan"), QStringLiteral("Status"), QStringLiteral("X vorher"), QStringLiteral("Y vorher"), QStringLiteral("Z vorher"),
                   QStringLiteral("X nachher"), QStringLiteral("Y nachher"), QStringLiteral("Z nachher"), QStringLiteral("Verschiebung cm"),
                   QStringLiteral("Drehung")});
        for (const ScanPose& p : in.poses) {
            const double shift = std::sqrt((p.ax - p.bx) * (p.ax - p.bx) + (p.ay - p.by) * (p.ay - p.by) + (p.az - p.bz) * (p.az - p.bz));
            h += QStringLiteral("<tr>");
            h += cell(p.label, false, true);
            h += cell(p.fixed ? QStringLiteral("festgehalten") : (p.moved ? QStringLiteral("bewegt") : QStringLiteral("unverändert")));
            h += cell(num(p.bx, 3), true) + cell(num(p.by, 3), true) + cell(num(p.bz, 3), true);
            h += cell(num(p.ax, 3), true) + cell(num(p.ay, 3), true) + cell(num(p.az, 3), true);
            h += cell(p.moved ? num(shift * 100.0, 1) : QStringLiteral("–"), true);
            h += cell(p.moved ? QStringLiteral("%1 %2").arg(num(p.angleDeg * angleFactor, 3), angleUnit) : QStringLiteral("–"), true);
            h += QStringLiteral("</tr>");
        }
        h += QStringLiteral("</table>");
    }

    if (in.target) {
        bool any = false;
        QString t = QString::fromLatin1(kTable);
        t += head({QStringLiteral("Scan"), QStringLiteral("Zielpunkte"), QStringLiteral("davon Sollpunkte"), QStringLiteral("Restfehler mm"),
                   QStringLiteral("Hinweis")});
        for (const ScanRow& s : in.target->scans) {
            if (s.points == 0 && s.computed == false && s.note.isEmpty())
                continue;
            any = true;
            t += QStringLiteral("<tr>") + cell(s.label, false, true) + cell(QString::number(s.points), true) +
                 cell(in.target->useSoll ? QString::number(s.sollPoints) : QStringLiteral("–"), true) + cell(mm(s.rmsM), true) +
                 cell(s.fixed ? QStringLiteral("festgehalten") : (s.computed ? QString() : QStringLiteral("nicht berechnet: ") + s.note)) +
                 QStringLiteral("</tr>");
        }
        t += QStringLiteral("</table>");
        if (any)
            h += QStringLiteral("<h2>Zielpunkte je Scan</h2>") + t;
    }

    if (!in.icpText.trimmed().isEmpty())
        h += QStringLiteral("<h2>Punktwolken (ICP)</h2><pre style=\"font-family:Courier New,monospace;font-size:8pt;\">%1</pre>").arg(esc(in.icpText));

    QStringList notes = in.remarks;
    if (in.target)
        notes << in.target->notes;
    notes.removeDuplicates();
    if (!notes.isEmpty()) {
        h += QStringLiteral("<h2>Hinweise</h2><ul>");
        for (const QString& n : notes)
            h += QStringLiteral("<li>%1</li>").arg(esc(n));
        h += QStringLiteral("</ul>");
    }

    // Schnitte: je Schnitt eine Seite mit den Bildern vorher und nachher
    QList<QPair<QString, QImage>> resources;
    for (size_t i = 0; i < in.sections.size(); ++i) {
        const SectionPicture& s = in.sections[i];
        const QImage b = QImage::fromData(s.beforePng), a = QImage::fromData(s.afterPng);
        if (b.isNull() || a.isNull())
            continue;
        const QString nb = QStringLiteral("secB%1").arg(i), na = QStringLiteral("secA%1").arg(i);
        resources << qMakePair(nb, b) << qMakePair(na, a);
        h += QStringLiteral("<h2 style=\"page-break-before:always;\">Schnitt %1</h2>").arg(esc(s.name));
        if (s.vertical)
            h += QStringLiteral("<p style=\"color:#555;\">Senkrechter Schnitt, Richtung %1° (von der X-Achse gegen den Uhrzeigersinn), Länge %2 m, Höhe %3 m bis %4 m, "
                                "Schnittbreite %5 m. Seitenansicht (Blick quer zur Ebene), jeder Scan in einer eigenen Farbe: Passen die Scans, "
                                "liegen Wände und Decken deckungsgleich; Versatz zeigt sich als doppelte Linie.</p>")
                     .arg(num(std::fmod(s.azimuth, 360.0), 2)).arg(num(s.length, 2)).arg(num(s.z0, 3)).arg(num(s.z1, 3)).arg(num(s.width, 3));
        else
            h += QStringLiteral("<p style=\"color:#555;\">Höhe Z = %1 m, Schnittbreite %2 m. Aufsicht auf die Punkte der Scheibe, jeder Scan in einer eigenen Farbe: "
                                "Passen die Scans, liegen Wände deckungsgleich; Versatz zeigt sich als doppelte Linie.</p>")
                     .arg(num(s.z, 3)).arg(num(s.width, 3));
        h += QStringLiteral("<table width=\"100%\" cellspacing=\"6\"><tr>"
                            "<td align=\"center\"><b>Vorher</b><br><img src=\"%1\" width=\"470\"></td>"
                            "<td align=\"center\"><b>Nachher</b><br><img src=\"%2\" width=\"470\"></td></tr></table>")
                 .arg(nb, na);
    }

    QByteArray data;
    QBuffer buf(&data);
    if (!buf.open(QIODevice::WriteOnly))
        return {};
    QPdfWriter pdf(&buf);
    pdf.setPageSize(QPageSize(QPageSize::A4));
    pdf.setPageOrientation(QPageLayout::Landscape);
    pdf.setPageMargins(QMarginsF(12, 12, 12, 12), QPageLayout::Millimeter);
    pdf.setTitle(in.title);
    pdf.setCreator(QStringLiteral("PointForge"));
    QTextDocument doc;
    QFont f = doc.defaultFont();
    f.setFamily(QStringLiteral("Arial"));
    f.setPointSizeF(8.5);
    doc.setDefaultFont(f);
    for (const auto& r : resources)
        doc.addResource(QTextDocument::ImageResource, QUrl(r.first), r.second);
    doc.setHtml(h);
    doc.print(&pdf);
    buf.close();
    return data;
}

}  // namespace pfreg
