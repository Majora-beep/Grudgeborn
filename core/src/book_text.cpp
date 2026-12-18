#include "gb/book_text.h"

namespace gb {

std::string escapeBookText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '&': out += "&amp;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string BookText::str(Format f) const {
    std::string out;
    if (f == Format::Plain) {
        for (const auto& b : blocks_) {
            switch (b.style) {
            case Style::Title: out += "== " + b.text + " ==\n"; break;
            case Style::Heading: out += "\n" + b.text + "\n"; break;
            case Style::Center: out += "   " + b.text + "\n"; break;
            case Style::Small: out += "  (" + b.text + ")\n"; break;
            case Style::Quote: out += "    " + b.text + "\n"; break;
            case Style::Rule: out += "  ----------------------------------------\n"; break;
            case Style::PageBreak: out += "\n"; break;
            case Style::Para: out += b.text + "\n"; break;
            }
        }
        return out;
    }
    // Skyrim's Book Menu: a small HTML subset. Font sizes are in the book font's points (body ~20). Titles and headlines
    // in Grudgeborn's blood-red ink (its dark fantasy theme), the rest in the page's own ink.
    for (const auto& b : blocks_) {
        const std::string t = escapeBookText(b.text);
        switch (b.style) {
        case Style::Title: out += "<p align='center'><font color='#5e140c'><font size='34'>" + t + "</font></font></p>\n"; break;
        case Style::Heading: out += "<p align='left'><font color='#5e140c'><font size='24'>" + t + "</font></font></p>\n"; break;
        case Style::Center: out += "<p align='center'>" + t + "</p>\n"; break;
        case Style::Small: out += "<p align='left'><font size='16'>" + t + "</font></p>\n"; break;
        case Style::Quote: out += "<p align='left'><i>" + t + "</i></p>\n"; break;
        case Style::Rule: out += "<p align='center'>~</p>\n"; break;
        case Style::PageBreak: out += "[pagebreak]\n"; break;
        case Style::Para: out += "<p align='left'>" + t + "</p>\n"; break;
        }
    }
    return out;
}

}  // namespace gb
