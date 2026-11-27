#include "TextImport.h"
#include <algorithm>
#include <cctype>
#include <fstream>

namespace pc::iotext {

namespace {
std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
}  // namespace

bool isSupportedExtension(const std::string& ext)
{
    const std::string e = lower(ext);
    return e == ".xyz" || e == ".txt" || e == ".asc" || e == ".pts" || e == ".csv"
        || e == ".xyzrgb" || e == ".ply";
}

ImportResult importFile(const std::filesystem::path& file, const ImportOptions& opt)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        ImportResult r;
        r.error = "Datei kann nicht geöffnet werden.";
        return r;
    }
    char magic[4] = {};
    in.read(magic, 4);
    in.close();
    const bool isPly = magic[0] == 'p' && magic[1] == 'l' && magic[2] == 'y'
                    && (magic[3] == '\n' || magic[3] == '\r');
    return isPly ? importPly(file, opt) : importAscii(file, opt);
}

}  // namespace pc::iotext
