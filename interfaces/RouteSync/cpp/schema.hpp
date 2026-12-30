// Reads a route document against the interface's JSON Schema: the few keywords that schema uses, no others.
#pragma once
#include "../../Common/cpp/letters.hpp"
#include "../../Common/cpp/skytouch.hpp"

#include <functional>

namespace routesync {

using skytouch::Json;
using skytouch::format;
using skytouch::show;

// The regular expressions of the schema: ^ $, characters, [classes], \d \p{L} \p{M} \p{N}, (a|b), ? * + {n,m}.
// (std::regex knows no letters beyond ASCII, and runs out of stack on a long picture.)
class Pattern {
public:
    explicit Pattern(const std::string& text) : p_(skytouch::codePoints(text)) {
        if (p_.size() < 2 || p_.front() != '^' || p_.back() != '$') bad();
        p_ = p_.substr(1, p_.size() - 2);
        whole_ = alternatives();
        if (i_ != p_.size()) bad();
    }
    bool fits(const std::u32string& v) const {
        for (auto& s : whole_)
            if (sequence(s, 0, v, 0, [&](size_t end) { return end == v.size(); })) return true;
        return false;
    }

private:
    struct Item;
    using Sequence = std::vector<Item>;
    struct Item {
        std::vector<std::pair<char32_t, char32_t>> ranges;          // one character of these
        bool letters = false, except = false;
        std::vector<Sequence> group;                                // or one of these
        size_t least = 1, most = 1;
    };
    using Next = std::function<bool(size_t)>;
    std::u32string p_;
    size_t i_ = 0;
    std::vector<Sequence> whole_;

    [[noreturn]] void bad() const { throw std::runtime_error("The schema has a pattern this tester can not read"); }
    char32_t take() { if (i_ >= p_.size()) bad(); return p_[i_++]; }
    bool next(char32_t c) { if (i_ < p_.size() && p_[i_] == c) { i_++; return true; } return false; }

    std::vector<Sequence> alternatives() {
        std::vector<Sequence> out(1);
        while (i_ < p_.size() && p_[i_] != ')') {
            if (next('|')) out.emplace_back();
            else out.back().push_back(item());
        }
        return out;
    }
    // behind a backslash: a character, or a class put into "to"
    void escaped(Item& to) {
        const char32_t c = take();
        if (c == 'd') to.ranges.push_back({'0', '9'});
        else if (c == 'p') { if (!next('{')) bad(); take(); if (!next('}')) bad(); to.letters = true; }     // L, M and N come together
        else to.ranges.push_back({single(c), single(c, true)});
    }
    char32_t single(char32_t c, bool again = false) {
        if (c != 'u') return c;
        if (again) return last_;
        last_ = 0;
        for (int n = 0; n < 4; n++) { const char32_t d = take(); last_ = last_ * 16 + (d <= '9' ? d - '0' : (d | 0x20) - 'a' + 10); }
        return last_;
    }
    char32_t last_ = 0;

    Item item() {
        Item t;
        const char32_t c = take();
        if (c == '(') { t.group = alternatives(); if (!next(')')) bad(); }
        else if (c == '[') {
            t.except = next('^');
            while (!next(']')) {
                const char32_t d = take();
                if (d == '\\') escaped(t); else t.ranges.push_back({d, d});
                if (i_ + 1 < p_.size() && p_[i_] == '-' && p_[i_ + 1] != ']') {
                    i_++;
                    Item end;
                    const char32_t e = take();
                    if (e == '\\') escaped(end); else end.ranges.push_back({e, e});
                    if (end.ranges.empty() || t.ranges.empty()) bad();
                    t.ranges.back().second = end.ranges[0].first;
                }
            }
        }
        else if (c == '\\') escaped(t);
        else if (std::u32string(U".*+?{}").find(c) != std::u32string::npos) bad();
        else t.ranges.push_back({c, c});

        const size_t many = static_cast<size_t>(-1);
        if (next('?')) { t.least = 0; }
        else if (next('*')) { t.least = 0; t.most = many; }
        else if (next('+')) t.most = many;
        else if (next('{')) {
            auto count = [&] { size_t n = 0; while (i_ < p_.size() && p_[i_] >= '0' && p_[i_] <= '9') n = n * 10 + (p_[i_++] - '0'); return n; };
            t.least = t.most = count();
            if (next(',')) t.most = i_ < p_.size() && p_[i_] == '}' ? many : count();
            if (!next('}')) bad();
        }
        return t;
    }

    static bool one(const Item& t, char32_t c) {
        bool in = t.letters && skytouch::isLetterMarkNumber(c);
        for (auto& r : t.ranges) in = in || (c >= r.first && c <= r.second);
        return in != t.except;
    }
    static bool sequence(const Sequence& s, size_t n, const std::u32string& v, size_t at, const Next& then) {
        if (n == s.size()) return then(at);
        const Item& t = s[n];
        const Next rest = [&](size_t end) { return sequence(s, n + 1, v, end, then); };
        if (!t.group.empty()) return times(t, 0, v, at, rest);
        size_t end = at;                            // as many as there are, then fewer
        while (end < v.size() && end - at < t.most && one(t, v[end])) end++;
        for (;; end--) {
            if (end - at < t.least) return false;
            if (rest(end)) return true;
            if (end == at) return false;
        }
    }
    static bool times(const Item& t, size_t done, const std::u32string& v, size_t at, const Next& rest) {
        if (done < t.most)
            for (auto& s : t.group)
                if (sequence(s, 0, v, at, [&](size_t end) { return end > at && times(t, done + 1, v, end, rest); })) return true;
        return done >= t.least && rest(at);
    }
};

inline bool isType(const Json& v, const std::string& type) {
    static const std::map<std::string, Json::Kind> kinds{{"object", Json::Kind::Object}, {"array", Json::Kind::List}, {"string", Json::Kind::Text}, {"number", Json::Kind::Number}, {"null", Json::Kind::Null}};
    return kinds.at(type) == v.kind();
}
inline bool same(const Json& a, const Json& b) { return a.kind() == b.kind() && a.str() == b.str(); }

// what is wrong with v
inline std::vector<std::string> faults(const Json& schema, const Json& v, const Json& root, const std::string& at = "") {
    using Texts = std::vector<std::string>;
    using Kind = Json::Kind;
    if (schema.has("$ref")) {
        const std::string ref = schema["$ref"].text();
        Texts found = faults(root["$defs"][ref.substr(ref.rfind('/') + 1)], v, root, at);
        if (!found.empty()) return found;
    }
    const std::string name = at.empty() ? "the document" : at;
    if (schema.has("type")) {
        const Json& type = schema["type"];
        std::string all;
        bool good = false;
        for (auto& t : type.kind() == Kind::List ? type.items() : std::vector<Json>{type}) {
            good = good || isType(v, t.text());
            all += (all.empty() ? "" : " or ") + t.text();
        }
        if (!good) return {name + ": must be " + all};
    }
    if (schema.has("const") && !same(v, schema["const"])) return {name + ": must be " + show(schema["const"])};
    if (schema.has("enum")) {
        const auto& values = schema["enum"].items();
        if (std::none_of(values.begin(), values.end(), [&](const Json& o) { return same(v, o); })) return {name + ": must be one of " + show(schema["enum"])};
    }
    Texts out;
    auto add = [&](const Texts& more) { out.insert(out.end(), more.begin(), more.end()); };
    if (v.kind() == Kind::Number) {
        const double low = schema["minimum"].number(v.number()), high = schema["maximum"].number(v.number());
        if (!(low <= v.number() && v.number() <= high)) out.push_back(name + format(": %g is not in %g..%g", v.number(), low, high));
    }
    if (v.kind() == Kind::Text) {
        const std::u32string text = skytouch::codePoints(v.text());
        const double most = schema["maxLength"].number(static_cast<double>(text.size()));
        if (static_cast<double>(text.size()) > most) out.push_back(name + format(": longer than %.0f characters", most));
        if (schema.has("pattern") && !Pattern(schema["pattern"].text()).fits(text)) {
            std::string shown = v.text();
            if (text.size() >= 60) {
                shown.clear();
                for (size_t i = 0; i < 57; i++) skytouch::appendUtf8(shown, text[i]);
                shown += "...";
            }
            out.push_back(name + ": " + show(shown) + " is not allowed here");
        }
    }
    if (v.kind() == Kind::List) {
        const double n = static_cast<double>(v.items().size()), least = schema["minItems"].number(0), most = schema["maxItems"].number(n);
        if (n < least || n > most) out.push_back(name + format(": %.0f entries, %.0f to %.0f are allowed", n, least, most));
        if (schema.has("items"))
            for (size_t i = 0; i < v.items().size(); i++) add(faults(schema["items"], v.items()[i], root, at + "[" + std::to_string(i) + "]"));
    }
    if (v.kind() == Kind::Object) {
        for (auto& k : schema["required"].items())
            if (!v.has(k.text())) out.push_back(name + ": \"" + k.text() + "\" is missing");
        for (auto& d : schema["dependentRequired"].members())
            for (auto& o : d.second.items())
                if (v.has(d.first) && !v.has(o.text())) out.push_back(name + ": \"" + d.first + "\" without \"" + o.text() + "\"");
        for (auto& p : schema["properties"].members())
            if (v.has(p.first)) add(faults(p.second, v[p.first], root, (at.empty() ? "" : at + ".") + p.first));
    }
    if (out.empty() && schema.has("anyOf")) {
        Texts shortest;
        for (auto& s : schema["anyOf"].items()) {
            const Texts one = faults(s, v, root, at);
            if (one.empty()) return out;
            if (shortest.empty() || one.size() < shortest.size()) shortest = one;
        }
        out.push_back(v.kind() == Kind::Object ? name + ": needs a name, or lat and lng" : shortest[0]);
    }
    return out;
}

// what is wrong with a document; v: what it says
inline std::vector<std::string> documentFaults(const std::string& data, const Json& schema, Json& v) {
    try {
        v = Json::parse(data, true);
    } catch (const std::exception& e) {
        return {std::string("not JSON in UTF-8: ") + e.what()};
    }
    std::vector<std::string> out = faults(schema, v, schema);
    if (out.empty()) {
        size_t size = 0;
        for (auto& w : v["waypoints"].items())
            if (w["symbol"].text().compare(0, 5, "data:") == 0) size += w["symbol"].text().size();
        if (size > 64000) out.push_back("waypoints: the pictures have " + std::to_string(size) + " characters together, 64,000 are allowed");
    }
    return out;
}

}  // namespace routesync
