#pragma once
#include <pc_core_export.h>
#include <string>
#include <vector>

// Inhaltsverzeichnis und Volltextsuche der Hilfe (Qt-frei, mit Tests). Die Themen sind Markdown-Texte; die erste Zeile
// "# Titel" ist der Titel. Querverweise stehen als [Text](topic:id). Die Gliederung kommt aus einer Textdatei (toc.txt):
// je Zeile eine Themen-ID, zwei Leerzeichen Einrueckung je Ebene, Zeilen mit # am Anfang sind Kommentare.
namespace pc::core {

struct HelpTopic {
    std::string id;
    std::string title;
    std::string parent;        // leer = oberste Ebene
    std::string text;          // Markdown
    int order = 0;             // Reihenfolge innerhalb der Gliederung
    std::string folded;        // Text in Kleinschreibung ohne Umlaute (fuer die Suche)
    std::vector<unsigned> foldedPos;   // je Byte von folded die Byteposition in text
};

struct HelpHit {
    std::string id;
    double score = 0;
    std::string snippet;       // Textausschnitt um die Fundstelle, ohne Markdown-Zeichen
};

class PC_CORE_EXPORT HelpIndex {
public:
    // Fuegt ein Thema hinzu oder ersetzt das mit gleicher ID. Titel aus der ersten Ueberschrift (sonst die ID).
    void addTopic(const std::string& id, const std::string& markdown, const std::string& parent = {});
    // Gliederung setzen (siehe oben). IDs ohne Thema werden gemeldet (validate), Themen ausserhalb der Gliederung kommen
    // ans Ende der obersten Ebene.
    void setToc(const std::string& tocText);

    const std::vector<HelpTopic>& topics() const { return m_topics; }
    const HelpTopic* find(const std::string& id) const;
    // IDs der Unterthemen in Gliederungsreihenfolge; parent leer = oberste Ebene.
    std::vector<std::string> children(const std::string& parent) const;
    // Alle Woerter der Anfrage muessen vorkommen (Gross-/Kleinschreibung und Umlaute egal); beste zuerst.
    std::vector<HelpHit> search(const std::string& query, size_t maxHits = 40) const;
    // IDs aller [..](topic:id)-Verweise im Thema.
    std::vector<std::string> links(const std::string& id) const;
    // Fehlerliste: Verweise auf fehlende Themen, Gliederungs-IDs ohne Thema, Themen ohne Titel/Text.
    std::vector<std::string> validate() const;

    // Kleinschreibung, ae/oe/ue-Umlaute und ss ohne Umlautzeichen (UTF-8). pos (optional) bekommt je Ausgabebyte die Eingabeposition.
    static std::string fold(const std::string& s, std::vector<unsigned>* pos = nullptr);
    static std::string parseTitle(const std::string& markdown, const std::string& fallback);

private:
    void sortTopics();
    std::vector<HelpTopic> m_topics;
    std::vector<std::string> m_tocOrder;   // IDs in der Reihenfolge der Gliederung
    std::vector<std::pair<std::string, std::string>> m_tocParent;   // ID -> Elternthema aus der Gliederung
};

}  // namespace pc::core
