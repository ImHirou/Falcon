#include "falcon/text/styled_text.hpp"

#include "falcon/util/text_util.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace falcon {
namespace {

constexpr int kMaxComponentDepth = 16;

struct Style {
    bool hasColor = false;
    std::uint32_t rgb = 0;
    bool bold = false;
    bool italic = false;
    bool underlined = false;
    bool strikethrough = false;
};

constexpr char kHexDigits[] = "0123456789abcdef";
constexpr std::uint32_t kLegacyColors[16] = {0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
                                             0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF};

struct NamedColor {
    const char* name;
    std::uint32_t rgb;
};
constexpr NamedColor kNamedColors[] = {
    {"black", 0x000000},      {"dark_blue", 0x0000AA}, {"dark_green", 0x00AA00}, {"dark_aqua", 0x00AAAA},
    {"dark_red", 0xAA0000},   {"dark_purple", 0xAA00AA}, {"gold", 0xFFAA00},     {"gray", 0xAAAAAA},
    {"dark_gray", 0x555555},  {"blue", 0x5555FF},      {"green", 0x55FF55},      {"aqua", 0x55FFFF},
    {"red", 0xFF5555},        {"light_purple", 0xFF55FF}, {"yellow", 0xFFFF55},  {"white", 0xFFFFFF}};

void append(StyledText& out, std::string text, const Style& style) {
    if (text.empty()) return;
    TextSpan span{std::move(text), style.rgb, style.hasColor, style.bold, style.italic, style.underlined, style.strikethrough};
    if (!out.empty()) {  // merge with the previous run when the style is the same
        TextSpan& last = out.back();
        if (last.hasColor == span.hasColor && (!span.hasColor || last.rgb == span.rgb) && last.bold == span.bold &&
            last.italic == span.italic && last.underlined == span.underlined && last.strikethrough == span.strikethrough) {
            last.text += span.text;
            return;
        }
    }
    out.push_back(std::move(span));
}

std::string lower(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return out;
}

// "#rrggbb" (the hex MiniMessage and chat components both use).
bool parseHexColor(std::string_view text, std::uint32_t& rgb) {
    if (text.size() != 7 || text[0] != '#') return false;
    std::uint32_t value = 0;
    for (std::size_t i = 1; i < 7; ++i) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
        const char* digit = std::strchr(kHexDigits, c);
        if (c == '\0' || digit == nullptr) return false;
        value = (value << 4) | static_cast<std::uint32_t>(digit - kHexDigits);
    }
    rgb = value;
    return true;
}

bool namedColor(std::string_view name, std::uint32_t& rgb) {
    if (parseHexColor(name, rgb)) return true;
    for (const NamedColor& c : kNamedColors) {
        if (name == c.name) {
            rgb = c.rgb;
            return true;
        }
    }
    return false;
}

// One <tag> of MiniMessage between `at` (the '<') and the '>' that closes it, split into its parts.
struct MiniTag {
    bool valid = false;
    bool closing = false;
    std::vector<std::string> parts;  // the name first, then its arguments (a gradient's colours)
    std::size_t end = 0;             // one past the '>'
};

MiniTag readMiniTag(std::string_view text, std::size_t at) {
    MiniTag tag;
    const std::size_t close = text.find('>', at + 1);
    if (close == std::string_view::npos || close - at > 96) return tag;
    std::string_view inner = text.substr(at + 1, close - at - 1);
    if (inner.empty()) return tag;
    if (inner.front() == '/') {
        tag.closing = true;
        inner.remove_prefix(1);
    }
    std::size_t start = 0;
    while (true) {
        const std::size_t colon = inner.find(':', start);
        tag.parts.push_back(lower(inner.substr(start, colon == std::string_view::npos ? inner.size() - start : colon - start)));
        if (colon == std::string_view::npos) break;
        start = colon + 1;
    }
    tag.valid = !tag.parts.empty() && !tag.parts[0].empty();
    tag.end = close + 1;
    return tag;
}

std::uint32_t mixColor(std::uint32_t a, std::uint32_t b, float t) {
    const auto channel = [&](int shift) {
        const float from = static_cast<float>((a >> shift) & 0xFFu), to = static_cast<float>((b >> shift) & 0xFFu);
        return static_cast<std::uint32_t>(std::lround(std::clamp(from + (to - from) * t, 0.0f, 255.0f))) << shift;
    };
    return channel(16) | channel(8) | channel(0);
}

std::uint32_t rainbowColor(float t) {  // a full turn of the hue, one step at a time
    const float h = std::clamp(t, 0.0f, 1.0f) * 6.0f;
    const float x = 1.0f - std::abs(std::fmod(h, 2.0f) - 1.0f);
    float r = 0.0f, g = 0.0f, b = 0.0f;
    if (h < 1.0f) r = 1.0f, g = x;
    else if (h < 2.0f) r = x, g = 1.0f;
    else if (h < 3.0f) g = 1.0f, b = x;
    else if (h < 4.0f) g = x, b = 1.0f;
    else if (h < 5.0f) r = x, b = 1.0f;
    else r = 1.0f, b = x;
    const auto channel = [](float v) { return static_cast<std::uint32_t>(std::lround(v * 255.0f)); };
    return (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

// How many characters are in `text` (for a gradient, which gives every one its own colour).
std::size_t characterCount(std::string_view text) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) ++n;
    }
    return n;
}

// Text that may carry formatting codes, starting from `base` (the parent's style): the section sign of the game, and
// the tags of MiniMessage (<red>, <#ff8800>, <bold>, </red>, <gradient:#ff0000:#00ff00>, <rainbow>), which servers
// put in names and messages as well.
void appendWithCodes(StyledText& out, std::string_view text, const Style& base) {
    Style style = base;
    std::vector<Style> opened;  // what a closing tag goes back to
    std::string run;
    for (std::size_t i = 0; i < text.size();) {
        // The section sign is U+00A7: C2 A7 in UTF-8.
        if (i + 2 < text.size() + 0 && static_cast<unsigned char>(text[i]) == 0xC2 && static_cast<unsigned char>(text[i + 1]) == 0xA7) {
            const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i + 2])));
            const char* hex = std::strchr(kHexDigits, code);
            const bool known = code != '\0' && (hex != nullptr || std::strchr("klmnor", code) != nullptr);
            if (known) {
                append(out, std::move(run), style);
                run.clear();
                if (hex != nullptr) {
                    style = Style{true, kLegacyColors[hex - kHexDigits], false, false, false, false};  // clears styles
                } else if (code == 'l') {
                    style.bold = true;
                } else if (code == 'm') {
                    style.strikethrough = true;
                } else if (code == 'n') {
                    style.underlined = true;
                } else if (code == 'o') {
                    style.italic = true;
                } else if (code == 'r') {
                    style = base;  // back to what the surrounding component says
                }  // 'k' (obfuscated) changes nothing here
                i += 3;
                continue;
            }
        }
        if (text[i] == '<') {
            const MiniTag tag = readMiniTag(text, i);
            if (tag.valid) {
                const std::string& name = tag.parts[0];
                std::uint32_t rgba = 0;
                const bool gradient = name == "gradient" || name == "rainbow";
                if (tag.closing) {
                    if (name == "reset" || name == "r" || name == "!" || gradient || namedColor(name, rgba) || name == "bold" || name == "b" ||
                        name == "italic" || name == "i" || name == "em" || name == "underlined" || name == "u" || name == "strikethrough" ||
                        name == "st" || name == "obfuscated" || name == "obf") {
                        append(out, std::move(run), style);
                        run.clear();
                        if (!opened.empty()) {  // back to the style the opening tag found
                            style = opened.back();
                            opened.pop_back();
                        }
                        i = tag.end;
                        continue;
                    }
                } else if (gradient) {
                    // <gradient:#a:#b>text</gradient>: the text from here to the closing tag, a colour for every character.
                    const std::string closing = "</" + name + ">";
                    const std::size_t closeAt = lower(text.substr(tag.end)).find(closing);
                    if (closeAt != std::string::npos) {
                        const std::string_view inner = text.substr(tag.end, closeAt);
                        append(out, std::move(run), style);
                        run.clear();
                        std::uint32_t from = 0xFFFFFFu, to = 0xFFFFFFu;
                        if (name == "gradient") {
                            if (tag.parts.size() >= 3) {
                                if (!namedColor(tag.parts[1], from) || !namedColor(tag.parts[2], to)) from = to = 0xFFFFFFu;
                            } else {
                                from = 0xFF5555u;
                                to = 0x5555FFu;
                            }
                        }
                        const std::size_t count = characterCount(inner);
                        std::size_t index = 0;
                        std::string piece;
                        for (std::size_t k = 0; k < inner.size();) {
                            const std::size_t width = (static_cast<unsigned char>(inner[k]) & 0x80) == 0x00 ? 1
                                                      : (static_cast<unsigned char>(inner[k]) & 0xE0) == 0xC0 ? 2
                                                      : (static_cast<unsigned char>(inner[k]) & 0xF0) == 0xE0 ? 3
                                                                                                             : 4;
                            piece.assign(inner.substr(k, width));
                            k += width;
                            const float t = count > 1 ? static_cast<float>(index) / static_cast<float>(count - 1) : 0.0f;
                            Style one = style;
                            one.hasColor = true;
                            one.rgb = name == "rainbow" ? rainbowColor(t) : mixColor(from, to, t);
                            append(out, std::move(piece), one);
                            ++index;
                        }
                        i = tag.end + closeAt + closing.size();
                        continue;
                    }
                } else if (name == "reset" || name == "r") {
                    append(out, std::move(run), style);
                    run.clear();
                    opened.push_back(style);
                    style = base;
                    i = tag.end;
                    continue;
                } else if (namedColor(name, rgba)) {
                    append(out, std::move(run), style);
                    run.clear();
                    opened.push_back(style);
                    style = Style{true, rgba, false, false, false, false};  // a colour clears the decorations, as in MiniMessage
                    i = tag.end;
                    continue;
                } else if (name == "bold" || name == "b" || name == "italic" || name == "i" || name == "em" || name == "underlined" ||
                           name == "u" || name == "strikethrough" || name == "st" || name == "obfuscated" || name == "obf") {
                    append(out, std::move(run), style);
                    run.clear();
                    opened.push_back(style);
                    if (name == "bold" || name == "b") style.bold = true;
                    else if (name == "italic" || name == "i" || name == "em") style.italic = true;
                    else if (name == "underlined" || name == "u") style.underlined = true;
                    else if (name == "strikethrough" || name == "st") style.strikethrough = true;
                    i = tag.end;
                    continue;
                }
            }
        }
        run.push_back(text[i++]);
    }
    append(out, std::move(run), style);
}

bool boolField(const nlohmann::json& obj, const char* key, bool fallback) {
    const auto it = obj.find(key);
    return it != obj.end() && it->is_boolean() ? it->get<bool>() : fallback;
}

void walk(const nlohmann::json& node, const Style& parent, int depth, StyledText& out) {
    if (depth > kMaxComponentDepth) return;
    if (node.is_string()) {
        appendWithCodes(out, node.get_ref<const std::string&>(), parent);
    } else if (node.is_number() || node.is_boolean()) {
        appendWithCodes(out, node.dump(), parent);
    } else if (node.is_array()) {
        for (const auto& child : node) walk(child, parent, depth + 1, out);
    } else if (node.is_object()) {
        Style style = parent;
        style.bold = boolField(node, "bold", style.bold);
        style.italic = boolField(node, "italic", style.italic);
        style.underlined = boolField(node, "underlined", style.underlined);
        style.strikethrough = boolField(node, "strikethrough", style.strikethrough);
        if (const auto color = node.find("color"); color != node.end() && color->is_string()) {
            const std::string& name = color->get_ref<const std::string&>();
            std::uint32_t rgb = 0;
            if (namedColor(lower(name), rgb)) {
                style.hasColor = true;
                style.rgb = rgb;
            }
        }
        if (const auto text = node.find("text"); text != node.end()) {
            walk(*text, style, depth + 1, out);
        } else if (const auto translate = node.find("translate"); translate != node.end() && translate->is_string()) {
            appendWithCodes(out, translate->get_ref<const std::string&>(), style);  // no translations here: the key
        }
        if (const auto extra = node.find("extra"); extra != node.end() && extra->is_array()) {
            for (const auto& child : *extra) walk(child, style, depth + 1, out);
        }
    }
}

}  // namespace

std::string plainText(const StyledText& styled) {
    std::string out;
    for (const TextSpan& span : styled) out += span.text;
    return out;
}

StyledText parseLegacyFormatting(std::string_view text) {
    StyledText out;
    appendWithCodes(out, text, Style{});
    return out;
}

StyledText parseChatComponent(const nlohmann::json& component) {
    StyledText out;
    walk(component, Style{}, 0, out);
    return out;
}

StyledText parseChatComponentJson(std::string_view jsonText) {
    const nlohmann::json parsed = nlohmann::json::parse(jsonText.begin(), jsonText.end(), nullptr, /*allow_exceptions=*/false);
    if (parsed.is_discarded()) return {};
    return parseChatComponent(parsed);
}

std::vector<StyledText> wrapStyledText(const TextMeasure& measure, const StyledText& styled, int maxWidth, std::size_t maxLines) {
    std::vector<StyledText> lines(1);
    int lineWidth = 0;

    const auto newLine = [&] {
        lines.emplace_back();
        lineWidth = 0;
    };
    const auto put = [&](const TextSpan& style, const std::string& piece) {
        if (piece.empty()) return;
        TextSpan span = style;
        span.text = piece;
        StyledText& line = lines.back();
        if (!line.empty() && line.back().hasColor == span.hasColor && line.back().rgb == span.rgb && line.back().bold == span.bold &&
            line.back().italic == span.italic && line.back().underlined == span.underlined &&
            line.back().strikethrough == span.strikethrough) {
            line.back().text += span.text;
        } else {
            line.push_back(std::move(span));
        }
        lineWidth += measure(piece, span.bold);
    };

    for (const TextSpan& span : styled) {
        std::string word;  // the characters since the last space (a word plus its trailing spaces)
        const auto flushWord = [&] {
            if (word.empty()) return;
            int w = measure(word, span.bold);
            // A word that does not fit goes to the next line; one that never fits is split by character.
            if (lineWidth > 0 && lineWidth + w > maxWidth && w <= maxWidth) newLine();
            if (w > maxWidth - lineWidth) {
                std::string piece;
                for (const char32_t cp : decodeUtf8(word)) {
                    const std::string ch = encodeUtf8(cp);
                    // Start a new line when this character no longer fits (never before the first one of a line).
                    if (lineWidth + measure(piece + ch, span.bold) > maxWidth && (lineWidth > 0 || !piece.empty())) {
                        put(span, piece);
                        piece.clear();
                        newLine();
                    }
                    piece += ch;
                }
                put(span, piece);
            } else {
                put(span, word);
            }
            word.clear();
        };
        for (const char c : span.text) {
            if (c == '\n') {
                flushWord();
                newLine();
            } else {
                word.push_back(c);
                if (c == ' ') flushWord();
            }
        }
        flushWord();
    }
    if (lines.size() > maxLines) lines.resize(maxLines);
    // A trailing empty line (the text ended with a newline) is not a line.
    while (lines.size() > 1 && lines.back().empty()) lines.pop_back();
    return lines;
}

}  // namespace falcon
