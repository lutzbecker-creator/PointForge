#include "E57ImportModule.h"
#include "E57Import.h"
#include "PanoramaCompose.h"
#include <pc/core/ExtensionRegistry.h>
#include <pc/core/IImportProvider.h>
#include <QBuffer>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <algorithm>
#include <cstring>
#include <filesystem>

using namespace pc;

namespace {

// Setzt die Pinhole-Bilder eines Scans zu einem equirektangularen JPEG zusammen. Welche Kameraachse und welches
// Bezugssystem die Pose hat, steht je nach Hersteller unterschiedlich in den Dateien: alle vier Moeglichkeiten
// werden gegen die Farben der Scanpunkte geprueft, die beste gewinnt. Ohne Farbpunkte gilt die E57-Norm.
// Liefert einen Hinweistext (leer = nichts zusammengesetzt).
QString composeFromFaces(ioe57::ScanData& scan, QByteArray& jpeg)
{
    using namespace ioe57;
    if (scan.faces.empty())
        return {};
    // 1. Bilder entschluesseln
    struct Decoded { QImage img; const PinholeFace* f; };
    std::vector<Decoded> dec;
    int badImage = 0, badCamera = 0;
    for (const PinholeFace& f : scan.faces) {
        QImage img = QImage::fromData(f.data.data(), static_cast<int>(f.data.size()));
        if (img.isNull()) {
            ++badImage;
            continue;
        }
        if (f.focalLength <= 0 || f.pixelWidth <= 0 || f.pixelHeight <= 0) {
            ++badCamera;
            continue;
        }
        dec.push_back({img.convertToFormat(QImage::Format_RGB888), &f});
    }
    if (dec.size() < 2) {
        const PinholeFace& f0 = scan.faces.front();
        QString head;
        for (size_t i = 0; i < std::min<size_t>(4, f0.data.size()); ++i)
            head += QStringLiteral("%1 ").arg(f0.data[i], 2, 16, QLatin1Char('0')).toUpper();
        QStringList fmts;
        for (const QByteArray& b : QImageReader::supportedImageFormats())
            fmts << QString::fromLatin1(b);
        return QStringLiteral("Pinhole-Bilder nicht verwendbar: %1 Bilder, davon nicht lesbar %2, ohne Kameraangaben %3. "
                              "Erstes Bild: Format %4, %5 Bytes, Anfang %6, Größe %7×%8, Brennweite %9, Pixelgröße %10×%11, "
                              "Hauptpunkt %12/%13. Qt kann lesen: %14")
            .arg(scan.faces.size()).arg(badImage).arg(badCamera)
            .arg(QString::fromStdString(f0.format)).arg(f0.data.size()).arg(head.trimmed())
            .arg(f0.width).arg(f0.height).arg(f0.focalLength).arg(f0.pixelWidth).arg(f0.pixelHeight)
            .arg(f0.principalX).arg(f0.principalY).arg(fmts.join(QLatin1Char(',')));
    }

    // 2. Kameras je Bezugssystem der Pose aufbauen: Pose relativ zur Datei (Scanner-Pose herausrechnen) oder zum Scan
    auto rot = [](const std::array<double, 16>& M) {   // 3x3 zeilenweise aus 4x4 spaltenweise
        return std::array<double, 9>{M[0], M[4], M[8], M[1], M[5], M[9], M[2], M[6], M[10]};
    };
    const std::array<double, 9> Rs = rot(scan.pose);
    auto buildFaces = [&](bool fileRelative) {
        std::vector<CamFace> faces;
        for (const Decoded& d : dec) {
            CamFace cf;
            cf.w = d.img.width();
            cf.h = d.img.height();
            cf.rgb.resize(static_cast<size_t>(cf.w) * static_cast<size_t>(cf.h) * 3);
            for (int y = 0; y < cf.h; ++y)
                std::memcpy(&cf.rgb[static_cast<size_t>(y) * static_cast<size_t>(cf.w) * 3], d.img.constScanLine(y),
                            static_cast<size_t>(cf.w) * 3);
            cf.fx = d.f->focalLength / d.f->pixelWidth;
            cf.fy = d.f->focalLength / d.f->pixelHeight;
            cf.cx = (d.f->principalX == 0 && d.f->principalY == 0) ? cf.w * 0.5 : d.f->principalX;
            cf.cy = (d.f->principalX == 0 && d.f->principalY == 0) ? cf.h * 0.5 : d.f->principalY;
            const std::array<double, 9> Rc = rot(d.f->pose);
            if (fileRelative) {                              // R = Rs^T * Rc
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        cf.R[static_cast<size_t>(r * 3 + c)] = Rs[static_cast<size_t>(0 * 3 + r)] * Rc[static_cast<size_t>(0 * 3 + c)]
                                                             + Rs[static_cast<size_t>(1 * 3 + r)] * Rc[static_cast<size_t>(1 * 3 + c)]
                                                             + Rs[static_cast<size_t>(2 * 3 + r)] * Rc[static_cast<size_t>(2 * 3 + c)];
            } else {
                cf.R = Rc;
            }
            faces.push_back(std::move(cf));
        }
        return faces;
    };

    // 3. Beste Kombination waehlen
    bool bestFile = true;
    CamModel bestModel = CamModel::MinusZ;
    double bestScore = 1e9;
    QString how = QStringLiteral("E57-Norm (keine Farbpunkte zum Prüfen)");
    std::vector<CamFace> chosen = buildFaces(true);
    if (scan.sampleRgb.size() >= 3 * 50) {
        for (bool fileRel : {true, false}) {
            std::vector<CamFace> faces = buildFaces(fileRel);
            for (CamModel model : {CamModel::MinusZ, CamModel::PlusZ}) {
                const double s = scoreFaces(faces, model, scan.sampleXyz, scan.sampleRgb);
                if (s < bestScore) {
                    bestScore = s; bestFile = fileRel; bestModel = model;
                    chosen = faces;
                }
            }
        }
        if (bestScore >= 1e8)
            how = QStringLiteral("keine Übereinstimmung mit den Scanpunkten gefunden, E57-Norm angenommen");
        else
            how = QStringLiteral("Farbabweichung zu den Scanpunkten %1 von 255").arg(bestScore, 0, 'f', 1);
        if (bestScore >= 1e8) { bestFile = true; bestModel = CamModel::MinusZ; chosen = buildFaces(true); }
    }

    // 4. Zusammensetzen und als JPEG ablegen
    int maxW = 0;
    for (const CamFace& f : chosen) maxW = std::max(maxW, f.w);
    const int W = std::clamp(maxW * 4, 2048, 12288), H = W / 2;
    const std::vector<uint8_t> px = composeEquirect(chosen, bestModel, W, H);
    QImage out(px.data(), W, H, W * 3, QImage::Format_RGB888);
    QBuffer buf(&jpeg);
    buf.open(QIODevice::WriteOnly);
    if (!out.save(&buf, "JPG", 97))
        return QStringLiteral("Das zusammengesetzte Panorama konnte nicht als JPEG gespeichert werden.");
    return QStringLiteral("%1 Bilder zu einem 360°-Panorama (%2 × %3) zusammengesetzt; Kamera %4, Pose bezogen auf %5; %6")
        .arg(dec.size()).arg(W).arg(H)
        .arg(bestModel == CamModel::MinusZ ? QStringLiteral("blickt entlang −Z") : QStringLiteral("blickt entlang +Z"),
             bestFile ? QStringLiteral("die Datei") : QStringLiteral("den Scan"), how);
}

class E57Provider : public core::IImportProvider {
public:
    QString formatName() const override { return QStringLiteral("E57"); }
    QStringList extensions() const override { return {QStringLiteral("e57")}; }

    core::ImportOutcome read(const QString& path, uint32_t firstStationIdx,
                             core::ProgressSink& progress) const override
    {
        ioe57::FileData data = ioe57::readE57(std::filesystem::path(path.toStdWString()), firstStationIdx,
                                              1'000'000, &progress);
        core::ImportOutcome out;
        out.format = QStringLiteral("E57");
        out.cancelled = data.cancelled;
        if (!data.error.empty())
            out.error = QString::fromStdString(data.error);

        // Pinhole-Bilder (Wuerfelseiten) zu einem Panorama zusammensetzen, falls kein fertiges Kugelbild da ist
        const QString fileName = QFileInfo(path).fileName();
        for (ioe57::ScanData& s : data.scans) {
            if (!s.panorama.empty() || s.faces.empty())
                continue;
            QByteArray jpeg;
            const QString note = composeFromFaces(s, jpeg);
            if (!jpeg.isEmpty()) {
                s.panorama.assign(jpeg.begin(), jpeg.end());
                s.panoramaFormat = "jpg";
            }
            if (!note.isEmpty())
                out.notes << QStringLiteral("%1 (%2): %3").arg(fileName, QString::fromStdString(s.name), note);
            s.faces.clear();
            s.faces.shrink_to_fit();
        }
        const QString base = QFileInfo(path).completeBaseName();
        bool rgb = false, intensity = false;
        int index = 0;
        for (ioe57::ScanData& s : data.scans) {
            ++index;
            core::ImportedScan scan;
            scan.name = s.name.empty() ? QStringLiteral("%1 – Scan %2").arg(base).arg(index)
                                       : QString::fromStdString(s.name);
            scan.sourceId = QString::fromStdString(s.guid);
            scan.pointCount = s.pointCount;
            scan.chunks = std::move(s.chunks);
            scan.hasPose = s.hasPose;
            if (s.hasPose) {
                for (int i = 0; i < 16; ++i)
                    scan.pose.data()[i] = s.pose[static_cast<size_t>(i)];
                scan.hasPosition = true;
                scan.position = base::Vec3d(s.position[0], s.position[1], s.position[2]);
            }
            if (!s.panorama.empty()) {
                scan.panorama = QByteArray(reinterpret_cast<const char*>(s.panorama.data()),
                                           static_cast<qsizetype>(s.panorama.size()));
                scan.panoramaFormat = QString::fromStdString(s.panoramaFormat);
            }
            out.skipped += s.skipped;
            rgb = rgb || s.hasRgb;
            intensity = intensity || s.hasIntensity;
            out.scans.push_back(std::move(scan));
        }
        QStringList fields = {QStringLiteral("X Y Z")};
        if (intensity) fields << QStringLiteral("Intensität");
        if (rgb) fields << QStringLiteral("RGB");
        out.description = fields.join(QStringLiteral(", "));
        if (!data.imageInfo.empty())
            out.notes << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(data.imageInfo));
        if (data.skippedScans > 0)
            out.description += QStringLiteral(" (%1 Scans ohne Punktdaten übersprungen)").arg(data.skippedScans);
        return out;
    }
};

}  // namespace

void E57ImportModule::registerExtensions(core::ExtensionRegistry& ext)
{
    ext.add<core::IImportProvider>(std::make_shared<E57Provider>());
}
