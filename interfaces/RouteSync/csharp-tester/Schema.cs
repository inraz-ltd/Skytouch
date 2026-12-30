// Reads a route document against the interface's JSON Schema: the few keywords that schema uses, no others.
using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using static System.FormattableString;
using static SkyTouch.Interfaces.StrictJson;

namespace SkyTouch.Interfaces;

public sealed class RouteSchema
{
    readonly JsonElement root;
    public RouteSchema()
    {
        using var file = typeof(RouteSchema).Assembly.GetManifestResourceStream("schema") ?? throw new Exception("Built without skytouch-route.schema.json");
        root = JsonDocument.Parse(file).RootElement.Clone();
    }

    /// <summary>What is wrong with a document</summary>
    /// <param name="v">what it says</param>
    public List<string> DocumentFaults(byte[] data, out JsonElement v)
    {
        v = default;
        try { v = Parse(data, true); }
        catch (FormatException e) { return ["not JSON in UTF-8: " + e.Message]; }
        var found = Faults(root, v, "");
        if (found.Count == 0)
        {
            int size = v.Get("waypoints").Items().Select(w => w.Get("symbol").Text() ?? "").Where(s => s.StartsWith("data:", StringComparison.Ordinal)).Sum(s => s.Length);
            if (size > 64000)
                found.Add($"waypoints: the pictures have {size} characters together, 64,000 are allowed");
        }
        return found;
    }

    static bool IsType(JsonElement v, string? type) => type switch
    {
        "object" => v.ValueKind == JsonValueKind.Object,
        "array" => v.ValueKind == JsonValueKind.Array,
        "string" => v.ValueKind == JsonValueKind.String,
        "number" => v.ValueKind == JsonValueKind.Number,
        "null" => v.ValueKind == JsonValueKind.Null,
        _ => throw new Exception("The schema has a type this tester does not know: " + type)
    };
    static bool Same(JsonElement a, JsonElement b) => a.ValueKind == b.ValueKind && a.ValueKind switch
    {
        JsonValueKind.Number => a.GetDouble() == b.GetDouble(),
        JsonValueKind.String => a.GetString() == b.GetString(),
        JsonValueKind.Array or JsonValueKind.Object => false,
        _ => true
    };

    static bool Fits(string pattern, string v)
    {
        // whole characters: .NET sees the two halves of one beyond U+FFFF. A letter, mark or number of another script counts as "a", all else as itself
        var plain = string.Concat(v.EnumerateRunes().Select(r => r.IsAscii ? ((char)r.Value).ToString() : Rune.GetUnicodeCategory(r) <= UnicodeCategory.OtherNumber ? "a" : r.IsBmp ? r.ToString() : "\uFFFD"));
        return Regex.IsMatch(plain, pattern.Replace(@"\p{L}\p{M}\p{N}", "A-Za-z0-9").TrimEnd('$') + @"\z");
    }

    List<string> Faults(JsonElement schema, JsonElement v, string at)
    {
        if (schema.Get("$ref").Text() is string there)
        {
            var found = Faults(root.Get("$defs").Get(there.Split('/')[^1])!.Value, v, at);
            if (found.Count > 0)
                return found;
        }
        var name = (at == "") ? "the document" : at;
        if (schema.Get("type") is JsonElement type)
        {
            var types = (type.ValueKind == JsonValueKind.Array ? type.EnumerateArray().Select(t => t.GetString()) : [type.GetString()]).ToArray();
            if (!types.Any(t => IsType(v, t)))
                return [$"{name}: must be {string.Join(" or ", types)}"];
        }
        if (schema.Get("const") is JsonElement constant && !Same(v, constant))
            return [$"{name}: must be {Show(constant)}"];
        if (schema.Get("enum") is JsonElement values && !values.EnumerateArray().Any(o => Same(v, o)))
            return [$"{name}: must be one of {Show(values)}"];
        var faults = new List<string>();
        if (((JsonElement?)v).Number() is double number)
        {
            double low = schema.Get("minimum").Number() ?? number, high = schema.Get("maximum").Number() ?? number;
            if (!(low <= number && number <= high))
                faults.Add($"{name}: {Short(number)} is not in {Short(low)}..{Short(high)}");
        }
        if (((JsonElement?)v).Text() is string text)
        {
            var characters = text.EnumerateRunes().ToArray();
            if (characters.Length > (schema.Get("maxLength").Number() ?? characters.Length))
                faults.Add($"{name}: longer than {schema.Get("maxLength")} characters");
            if (schema.Get("pattern").Text() is string pattern && !Fits(pattern, text))
                faults.Add($"{name}: {Show(characters.Length < 60 ? text : string.Concat(characters.Take(57)) + "...")} is not allowed here");
        }
        if (v.ValueKind == JsonValueKind.Array)
        {
            int n = v.GetArrayLength();
            double least = schema.Get("minItems").Number() ?? 0, most = schema.Get("maxItems").Number() ?? n;
            if (n < least || n > most)
                faults.Add(Invariant($"{name}: {n} entries, {least} to {most} are allowed"));
            int i = 0;
            if (schema.Get("items") is JsonElement each)
                foreach (var item in v.EnumerateArray())
                    faults.AddRange(Faults(each, item, $"{at}[{i++}]"));
        }
        if (v.ValueKind == JsonValueKind.Object)
        {
            faults.AddRange(schema.Get("required").Items().Select(k => k.GetString()!).Where(k => v.Get(k) is null).Select(k => $"{name}: \"{k}\" is missing"));
            if (schema.Get("dependentRequired") is JsonElement dependent)
                foreach (var d in dependent.EnumerateObject())
                    faults.AddRange(d.Value.EnumerateArray().Select(o => o.GetString()!).Where(o => v.Get(d.Name) is not null && v.Get(o) is null).Select(o => $"{name}: \"{d.Name}\" without \"{o}\""));
            if (schema.Get("properties") is JsonElement properties)
                foreach (var p in properties.EnumerateObject())
                    if (v.Get(p.Name) is JsonElement member)
                        faults.AddRange(Faults(p.Value, member, (at == "" ? "" : at + ".") + p.Name));
        }
        if (faults.Count == 0 && schema.Get("anyOf") is JsonElement any)
        {
            var found = any.EnumerateArray().Select(s => Faults(s, v, at)).ToArray();
            if (found.All(f => f.Count > 0))
                faults.Add(v.ValueKind == JsonValueKind.Object ? name + ": needs a name, or lat and lng" : found.MinBy(f => f.Count)![0]);
        }
        return faults;
    }
}
