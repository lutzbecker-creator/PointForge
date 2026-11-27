#include <pc/core/Translation.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QSettings>
#include <QTranslator>
#include <QXmlStreamReader>
#include <algorithm>
#include <memory>

namespace pc::core {

namespace {

QString keyOf(const QString& context, const QString& source)
{
    return context + QLatin1Char('\x1f') + source;
}

// Uebersetzer, der eine .ts-Datei direkt liest (Qt kennt sonst nur das binaere .qm-Format).
class CatalogTranslator : public QTranslator {
public:
    explicit CatalogTranslator(QHash<QString, QString> table) : m_table(std::move(table)) {}
    QString translate(const char* context, const char* sourceText, const char* /*disambiguation*/ = nullptr,
                      int /*n*/ = -1) const override
    {
        const auto it = m_table.constFind(keyOf(QString::fromUtf8(context), QString::fromUtf8(sourceText)));
        return it == m_table.constEnd() ? QString() : it.value();
    }
    bool isEmpty() const override { return m_table.isEmpty(); }

private:
    QHash<QString, QString> m_table;
};

std::unique_ptr<CatalogTranslator> g_catalog;
std::unique_ptr<QTranslator> g_qtBase;

QString languageName(const QString& code)
{
    if (code == QLatin1String("en"))
        return QStringLiteral("English");
    const QString n = QLocale(code).nativeLanguageName();
    return n.isEmpty() ? code : n.left(1).toUpper() + n.mid(1);
}

}  // namespace

QString translationsDir()
{
    if (!QCoreApplication::instance())
        return {};                                              // z. B. in Tests ohne Anwendungsobjekt
    return QCoreApplication::applicationDirPath() + QStringLiteral("/translations");
}

QHash<QString, QString> readTranslationFile(const QString& path, QString* languageTag)
{
    QHash<QString, QString> table;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return table;
    QXmlStreamReader xml(&f);
    QString context, source, translation;
    bool unfinished = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const QStringView n = xml.name();
            if (n == u"TS") {
                if (languageTag)
                    *languageTag = xml.attributes().value(QStringLiteral("language")).toString();
            } else if (n == u"name" && context.isEmpty()) {
                context = xml.readElementText();
            } else if (n == u"message") {
                source.clear();
                translation.clear();
                unfinished = false;
            } else if (n == u"source") {
                source = xml.readElementText();
            } else if (n == u"translation") {
                const QString type = xml.attributes().value(QStringLiteral("type")).toString();
                unfinished = type == QLatin1String("unfinished") || type == QLatin1String("vanished") || type == QLatin1String("obsolete");
                translation = xml.readElementText();
            }
        } else if (xml.isEndElement()) {
            const QStringView n = xml.name();
            if (n == u"message") {
                if (!unfinished && !source.isEmpty() && !translation.isEmpty())
                    table.insert(keyOf(context, source), translation);
            } else if (n == u"context") {
                context.clear();
            }
        }
    }
    return table;
}

QList<LanguageInfo> availableLanguages(const QString& dir)
{
    QList<LanguageInfo> out;
    out.append({QStringLiteral("de"), QStringLiteral("Deutsch")});
    if (dir.isEmpty())
        return out;
    QStringList codes;
    const QStringList files = QDir(dir).entryList({QStringLiteral("pointforge_*.ts")}, QDir::Files);
    for (const QString& f : files) {
        const QString code = QFileInfo(f).completeBaseName().mid(QStringLiteral("pointforge_").size());
        if (!code.isEmpty() && code != QLatin1String("de"))
            codes << code;
    }
    std::sort(codes.begin(), codes.end());
    for (const QString& c : codes)
        out.append({c, languageName(c)});
    return out;
}

bool installLanguage(const QString& code, const QString& dir)
{
    if (code.isEmpty() || code == QLatin1String("de"))
        return true;                                           // Ausgangssprache
    auto table = readTranslationFile(dir + QStringLiteral("/pointforge_") + code + QStringLiteral(".ts"));
    if (table.isEmpty())
        return false;
    if (g_catalog)
        QCoreApplication::removeTranslator(g_catalog.get());
    g_catalog = std::make_unique<CatalogTranslator>(std::move(table));
    QCoreApplication::installTranslator(g_catalog.get());
    // Standardtexte von Qt (Dialogknoepfe usw.), falls die Qt-Uebersetzungen mitgeliefert sind
    g_qtBase = std::make_unique<QTranslator>();
    if (g_qtBase->load(QStringLiteral("qtbase_") + code, QLibraryInfo::path(QLibraryInfo::TranslationsPath))
        || g_qtBase->load(QStringLiteral("qtbase_") + code, dir))
        QCoreApplication::installTranslator(g_qtBase.get());
    else
        g_qtBase.reset();
    return true;
}

QString savedLanguageCode()
{
    QSettings s("PointForge", "PointForge");
    return s.value(QStringLiteral("ui/languageCode"), QStringLiteral("de")).toString();
}

void saveLanguageCode(const QString& code)
{
    QSettings s("PointForge", "PointForge");
    s.setValue(QStringLiteral("ui/languageCode"), code);
}

QString uiText(const QString& german)
{
    if (german.isEmpty())
        return german;
    return QCoreApplication::translate("UI", german.toUtf8().constData());
}

}  // namespace pc::core
