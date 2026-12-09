#pragma once
// A tiny document builder for text the player reads in game: the broadsheet now, letters later.
// It knows two outputs: Skyrim's book markup (the subset of HTML the Book Menu draws, plus
// [pagebreak]) and plain text for logs and the headless test. Nothing in it is specific to the
// broadsheet, so the courier letters can share it.
#include <string>
#include <vector>

namespace gb {

class BookText {
public:
    enum class Format { Plain, Skyrim };
    enum class Style { Para, Center, Title, Heading, Small, Quote, Rule, PageBreak };

    BookText& title(std::string t) { return add(Style::Title, std::move(t)); }        // big, centred
    BookText& heading(std::string t) { return add(Style::Heading, std::move(t)); }    // a headline
    BookText& center(std::string t) { return add(Style::Center, std::move(t)); }
    BookText& fine(std::string t) { return add(Style::Small, std::move(t)); }         // datelines, fine print (not "small": a Windows macro)
    BookText& para(std::string t) { return add(Style::Para, std::move(t)); }
    BookText& quote(std::string t) { return add(Style::Quote, std::move(t)); }
    BookText& rule() { return add(Style::Rule, {}); }
    BookText& pageBreak() { return add(Style::PageBreak, {}); }

    bool empty() const { return blocks_.empty(); }
    std::string str(Format f) const;

private:
    struct Block {
        Style style;
        std::string text;
    };
    BookText& add(Style s, std::string t) {
        blocks_.push_back({ s, std::move(t) });
        return *this;
    }
    std::vector<Block> blocks_;
};

// The Book Menu reads '<' and '&' as markup: escape text that came from the world (names, places).
std::string escapeBookText(const std::string& s);

}  // namespace gb
