#pragma once
#include <pc_core_export.h>
#include <QHash>
#include <QList>
#include <QString>

namespace pc::core {

// Mehrsprachigkeit. Ausgangssprache der Texte im Quelltext ist Deutsch; Uebersetzungen liegen als Qt-.ts-Dateien
// (translations/pointforge_<code>.ts, z. B. pointforge_en.ts) neben der EXE und werden beim Start gelesen (kein lrelease noetig).
// Die Sprache gilt nach einem Neustart.

struct LanguageInfo {
    QString code;     // "de", "en", ...
    QString name;     // Anzeigename in der eigenen Sprache
};

// Verzeichnis der Uebersetzungsdateien (neben der EXE).
PC_CORE_EXPORT QString translationsDir();

// Deutsch (Ausgangssprache) zuerst, danach alle gefundenen .ts-Dateien nach Code sortiert.
PC_CORE_EXPORT QList<LanguageInfo> availableLanguages(const QString& dir = translationsDir());

// Gewaehlte Sprache am Start installieren ("de" oder leer = nichts zu tun). Liefert false, wenn die Datei fehlt oder leer ist.
PC_CORE_EXPORT bool installLanguage(const QString& code, const QString& dir = translationsDir());

// Gespeicherter Sprachcode (QSettings), Standard "de".
PC_CORE_EXPORT QString savedLanguageCode();
PC_CORE_EXPORT void saveLanguageCode(const QString& code);

// Uebersetzt einen deutschen Oberflaechentext (Kontext "UI"). Ohne Eintrag kommt der Text unveraendert zurueck.
PC_CORE_EXPORT QString uiText(const QString& german);

// Liest eine .ts-Datei in eine Tabelle (Kontext + '\x1f' + Quelltext -> Uebersetzung); unfertige/leere Eintraege fehlen.
// Wird von installLanguage benutzt und ist fuer Tests offen.
PC_CORE_EXPORT QHash<QString, QString> readTranslationFile(const QString& path, QString* languageTag = nullptr);

}  // namespace pc::core
