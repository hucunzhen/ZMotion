namespace PlatformConfig.Editor;

internal static class ValueKinds
{
    public static IReadOnlyList<string> All { get; } =
        ["string", "number", "boolean", "null", "object", "array"];
}