#include "E57Import.h"
#include "E57Convert.h"
#include <pc/core/ChunkAccumulator.h>
#include <E57SimpleReader.h>
#include <algorithm>
#include <exception>

namespace pc::ioe57 {

namespace {

std::string utf8(const std::filesystem::path& p)
{
    const auto u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

// Liest die Panoramabilder (images2D, Kugelprojektion) und ordnet sie den Scans zu: zuerst ueber
// associatedData3DGuid, sonst (fehlende oder unbekannte GUID) in der Reihenfolge der Bilder. Fehler hier ueberspringen
// nur das Bild, nie den Import. Liefert einen kurzen Bericht fuer die Statuszeile.
std::string readPanoramas(e57::Reader& reader, std::vector<ScanData>& scans)
{
    int total = 0, spherical = 0, pinhole = 0, cylindrical = 0, visual = 0, other = 0, assigned = 0, unmatched = 0;
    try {
        const int64_t count = reader.GetImage2DCount();
        total = static_cast<int>(count);
        std::vector<PinholeFace> loose;           // Pinhole-Bilder ohne erkennbaren Scan
        int sphericalSeen = 0;
        for (int64_t i = 0; i < count; ++i) {
            try {
                e57::Image2D header;
                if (!reader.ReadImage2D(i, header))
                    continue;
                e57::Image2DProjection projection = e57::ProjectionNone;
                e57::Image2DType type = e57::ImageNone;
                e57::Image2DType maskType = e57::ImageNone;
                e57::Image2DType visualType = e57::ImageNone;
                int64_t width = 0, height = 0, size = 0;
                if (!reader.GetImage2DSizes(i, projection, type, width, height, size, maskType, visualType)) {
                    ++other;
                    continue;
                }
                if (projection == e57::ProjectionPinhole) ++pinhole;
                else if (projection == e57::ProjectionCylindrical) ++cylindrical;
                else if (projection == e57::ProjectionVisual) ++visual;
                else if (projection != e57::ProjectionSpherical) ++other;
                if (projection == e57::ProjectionPinhole && size > 0 && size <= (int64_t(1) << 30)
                    && (type == e57::ImageJPEG || type == e57::ImagePNG)) {
                    PinholeFace face;
                    face.data.resize(static_cast<size_t>(size));
                    if (reader.ReadImage2DData(i, projection, type, face.data.data(), 0, size) == size) {
                        face.format = type == e57::ImagePNG ? "png" : "jpg";
                        const auto& ph = header.pinholeRepresentation;
                        face.width = ph.imageWidth > 0 ? ph.imageWidth : width;
                        face.height = ph.imageHeight > 0 ? ph.imageHeight : height;
                        face.focalLength = ph.focalLength;
                        face.pixelWidth = ph.pixelWidth;
                        face.pixelHeight = ph.pixelHeight;
                        face.principalX = ph.principalPointX;
                        face.principalY = ph.principalPointY;
                        const auto& q = header.pose.rotation;
                        const auto& t = header.pose.translation;
                        face.pose = poseToMatrix(q.w, q.x, q.y, q.z, t.x, t.y, t.z);
                        // Zuordnung: GUID, sonst einziger Scan, sonst der Reihe nach verteilt (spaeter)
                        ScanData* owner = nullptr;
                        if (!header.associatedData3DGuid.empty())
                            for (ScanData& s : scans)
                                if (s.guid == header.associatedData3DGuid) { owner = &s; break; }
                        if (!owner && scans.size() == 1)
                            owner = &scans[0];
                        if (owner)
                            owner->faces.push_back(std::move(face));
                        else
                            loose.push_back(std::move(face));
                    }
                }
                if (projection != e57::ProjectionSpherical)
                    continue;
                ++spherical;
                if (size <= 0 || size > (int64_t(1) << 30)
                    || (type != e57::ImageJPEG && type != e57::ImagePNG))
                    continue;
                ScanData* target = nullptr;
                if (!header.associatedData3DGuid.empty())
                    for (ScanData& s : scans)
                        if (s.guid == header.associatedData3DGuid && s.panorama.empty()) {
                            target = &s;
                            break;
                        }
                if (!target) {                                  // Zuordnung nach Reihenfolge der Kugelbilder
                    if (static_cast<size_t>(sphericalSeen) < scans.size() && scans[static_cast<size_t>(sphericalSeen)].panorama.empty())
                        target = &scans[static_cast<size_t>(sphericalSeen)];
                }
                ++sphericalSeen;
                if (!target) {
                    ++unmatched;
                    continue;
                }
                std::vector<uint8_t> buf(static_cast<size_t>(size));
                const int64_t got = reader.ReadImage2DData(i, projection, type, buf.data(), 0, size);
                if (got != size)
                    continue;
                target->panorama = std::move(buf);
                target->panoramaFormat = type == e57::ImagePNG ? "png" : "jpg";
                ++assigned;
            } catch (...) {
            }
        }
 // Lose Bilder gleichmaessig der Reihe nach auf die Scans verteilen
        if (!loose.empty() && !scans.empty())
            for (size_t k = 0; k < loose.size(); ++k)
                scans[k * scans.size() / loose.size()].faces.push_back(std::move(loose[k]));
    } catch (...) {
    }
    std::string r = "Bilder in der Datei: " + std::to_string(total);
    if (total > 0) {
        r += " (Kugel " + std::to_string(spherical) + ", Pinhole " + std::to_string(pinhole) + ", Zylinder "
             + std::to_string(cylindrical) + ", Visual " + std::to_string(visual) + ", andere " + std::to_string(other)
             + "), als 360°-Bild übernommen: " + std::to_string(assigned);
        if (unmatched > 0)
            r += ", nicht zuordenbar: " + std::to_string(unmatched);
    }
    return r;
}

}  // namespace

FileData readE57(const std::filesystem::path& file, uint32_t firstStationIdx, size_t chunkPoints,
                 core::ProgressSink* progress)
{
    FileData res;
    try {
        e57::Reader reader(utf8(file), e57::ReaderOptions{});
        if (!reader.IsOpen()) {
            res.error = "Die E57-Datei kann nicht geöffnet werden.";
            return res;
        }
        const int64_t scanCount = reader.GetData3DCount();
        if (scanCount <= 0) {
            res.error = "Die E57-Datei enthält keine 3D-Scans (vielleicht nur Bilder).";
            return res;
        }

        std::vector<e57::Data3D> headers(static_cast<size_t>(scanCount));
        int64_t totalPoints = 0;
        for (int64_t i = 0; i < scanCount; ++i) {
            reader.ReadData3D(i, headers[static_cast<size_t>(i)]);
            totalPoints += static_cast<int64_t>(headers[static_cast<size_t>(i)].pointCount);
        }

        int64_t done = 0;
        for (int64_t i = 0; i < scanCount; ++i) {
            const e57::Data3D& hdr = headers[static_cast<size_t>(i)];
            const auto& f = hdr.pointFields;
            const bool cartesian = f.cartesianXField && f.cartesianYField && f.cartesianZField;
            const bool spherical = !cartesian && f.sphericalRangeField && f.sphericalAzimuthField
                                   && f.sphericalElevationField;
            if ((!cartesian && !spherical) || hdr.pointCount == 0) {
                ++res.skippedScans;
                continue;
            }
            const bool withRgb = f.colorRedField && f.colorGreenField && f.colorBlueField;
            const bool withIntensity = f.intensityField;

            ScanData scan;
            scan.name = hdr.name;
            scan.guid = hdr.guid;
            const auto& q = hdr.pose.rotation;
            const auto& t = hdr.pose.translation;
            scan.hasPose = !isIdentityPose(q.w, q.x, q.y, q.z, t.x, t.y, t.z);
            scan.pose = poseToMatrix(q.w, q.x, q.y, q.z, t.x, t.y, t.z);
            scan.position = {t.x, t.y, t.z};
            scan.hasRgb = withRgb;
            scan.hasIntensity = withIntensity;

            // Puffer fuer einen Block; die Kopfzeile bestimmt, welche Felder angelegt werden.
            const int64_t block = std::min<int64_t>(static_cast<int64_t>(hdr.pointCount), 65536);
            e57::Data3D bufHeader = hdr;
            bufHeader.pointCount = static_cast<size_t>(block);
            e57::Data3DPointsData_t<double> buf(bufHeader);
            e57::CompressedVectorReader vr = reader.SetUpData3DPointsData(i, static_cast<size_t>(block), buf);

            const uint32_t stationIdx = firstStationIdx + static_cast<uint32_t>(res.scans.size());
            core::ChunkAccumulator acc(scan.chunks, chunkPoints, stationIdx, withRgb, withIntensity);
            const double rMax = hdr.colorLimits.colorRedMaximum;
            const double gMax = hdr.colorLimits.colorGreenMaximum;
            const double bMax = hdr.colorLimits.colorBlueMaximum;
            const double iLo = hdr.intensityLimits.intensityMinimum;
            const double iHi = hdr.intensityLimits.intensityMaximum;

            const int64_t sampleStride = std::max<int64_t>(1, static_cast<int64_t>(hdr.pointCount) / 20000);
            int64_t sampleCounter = 0;
            unsigned long got = 0;
            while ((got = vr.read()) > 0) {
                for (unsigned long k = 0; k < got; ++k) {
                    double x = 0, y = 0, z = 0;
                    bool valid = true;
                    if (cartesian) {
                        if (buf.cartesianInvalidState && buf.cartesianInvalidState[k] != 0) valid = false;
                        x = buf.cartesianX[k]; y = buf.cartesianY[k]; z = buf.cartesianZ[k];
                    } else {
                        if (buf.sphericalInvalidState && buf.sphericalInvalidState[k] != 0) valid = false;
                        sphericalToCartesian(buf.sphericalRange[k], buf.sphericalAzimuth[k],
                                             buf.sphericalElevation[k], x, y, z);
                    }
                    if (!valid) { ++scan.skipped; continue; }

                    uint8_t rgb[3] = {200, 200, 200};
                    const uint8_t* rgbPtr = nullptr;
                    if (withRgb && buf.colorRed && buf.colorGreen && buf.colorBlue
                        && !(buf.isColorInvalid && buf.isColorInvalid[k] != 0)) {
                        rgb[0] = scaleColor(buf.colorRed[k], rMax);
                        rgb[1] = scaleColor(buf.colorGreen[k], gMax);
                        rgb[2] = scaleColor(buf.colorBlue[k], bMax);
                        rgbPtr = rgb;
                    }
                    float intensity = 0.f;
                    if (withIntensity && buf.intensity)
                        intensity = normalizeIntensity(buf.intensity[k], iLo, iHi);
                    if (!acc.add(x, y, z, rgbPtr, intensity))
                        ++scan.skipped;
                    else if (rgbPtr && (++sampleCounter % sampleStride) == 0 && scan.sampleRgb.size() < 3 * 20000) {
                        scan.sampleXyz.push_back(static_cast<float>(x));
                        scan.sampleXyz.push_back(static_cast<float>(y));
                        scan.sampleXyz.push_back(static_cast<float>(z));
                        scan.sampleRgb.insert(scan.sampleRgb.end(), rgb, rgb + 3);
                    }
                }
                done += static_cast<int64_t>(got);
                if (progress) {
                    progress->report(totalPoints ? static_cast<int>(100 * done / totalPoints) : 100);
                    if (progress->isCancelled()) {
                        vr.close();
                        res.cancelled = true;
                        return res;
                    }
                }
            }
            vr.close();
            acc.finish();
            scan.pointCount = acc.count();
            if (scan.pointCount > 0)
                res.scans.push_back(std::move(scan));
        }
        res.imageInfo = readPanoramas(reader, res.scans);
        reader.Close();
        if (res.scans.empty())
            res.error = "Die E57-Datei enthält keine lesbaren Punkte.";
    } catch (const std::exception& e) {
        res.scans.clear();
        res.error = std::string("E57-Fehler: ") + e.what();
    } catch (...) {
        res.scans.clear();
        res.error = "Unbekannter Fehler beim Lesen der E57-Datei.";
    }
    return res;
}

}  // namespace pc::ioe57
