// The privacy boundary for every line that leaves the browser (crash reports, the log download, the error card): no
// command line, query value, secret or token survives, while source locations and game asset paths stay readable.

/** Mount points every game has; the engine logs the others ("Mount point added") and the page adds them as it sees them. */
export const KNOWN_MOUNTS: readonly string[] = ["/Game/", "/Engine/", "/Script/", "/Memory/", "/Temp/", "/Config/"];

export const COMMAND_LINE_REMOVED = "[command line removed]";
export const TOKEN_REMOVED = "[token removed]";

/** The engine's crash id is random and the report's own key: it is kept so a player can quote it. */
const CRASH_GUID = /^UECC-\w+-[0-9A-F]{32}_\d+$/;
const COMMAND_LINE = /Command ?Line\s*:|UE_RUN CONFIG|staged_cmdline/i;

/** Each alternative is one kind of secret, tried left to right at each position (one linear pass over the line). */
const PATTERN = new RegExp(
  [
    String.raw`\[File:([^\]\n]*)\]`,
    String.raw`\?[^\s"'<>]*`,
    String.raw`(-?\b(?:auth\w*|token|password|passwd|secret|key|code|ticket|session\w*|epicapp\w*|exchangecode)\s*[=:]\s*)(?:"[^"\n]*"|\S+)`,
    String.raw`eyJ[\w-]*\.[\w-]+\.[\w-]*`,
    String.raw`[A-Za-z0-9+/_-]{32,}={0,2}`,
  ].join("|"),
  "gi",
);
/** A run with no slash that long is a key or a hash, never a word. */
const LONG_NAME = /[A-Za-z0-9+_-]{32,}={0,2}/g;

/** Source file extensions a [File:] location may keep whole. */
export const SOURCE_EXTENSIONS: readonly string[] = [
  "c",
  "cc",
  "cpp",
  "cxx",
  "c++",
  "h",
  "hh",
  "hpp",
  "hxx",
  "inl",
  "ipp",
  "inc",
  "m",
  "mm",
];
/** Folders a kept source path starts at (relative paths) or passes through (absolute ones). */
export const SOURCE_ROOTS: readonly string[] = [
  "Engine",
  "Runtime",
  "Developer",
  "Editor",
  "ThirdParty",
  "Plugins",
  "Source",
  "Intermediate",
  "emsdk",
];

export function redactLine(line: string, mounts: readonly string[] = KNOWN_MOUNTS): string {
  return COMMAND_LINE.test(line) ? COMMAND_LINE_REMOVED : redactText(line, mounts);
}

function redactText(text: string, mounts: readonly string[]): string {
  return text.replace(PATTERN, (match: string, file: string | undefined, secretKey: string | undefined) => {
    if (file !== undefined)
      return "[File:" + (isSourcePath(file) ? maskLongNames(portableSourcePath(file)) : redactText(file, mounts)) + "]";
    if (match.startsWith("?")) return match.indexOf("=") > 0 ? "?[query removed]" : match;
    if (secretKey !== undefined) return secretKey + "[removed]";
    if (CRASH_GUID.test(match)) return match;
    return isMountedPath(match, mounts) ? maskLongNames(match) : TOKEN_REMOVED;
  });
}

const maskLongNames = (path: string): string =>
  path.replace(LONG_NAME, (m) => (CRASH_GUID.test(m) ? m : TOKEN_REMOVED));

const isMountedPath = (run: string, mounts: readonly string[]): boolean => mounts.some((m) => run.startsWith(m));

/** A compiler's source location: a C/C++ file under one of the source roots, written in any separator style. */
export function isSourcePath(path: string): boolean {
  const extension = /\.([\w+]+)$/.exec(path)?.[1]?.toLowerCase() ?? "";
  if (!SOURCE_EXTENSIONS.includes(extension)) return false;
  const absolute = /^(?:[A-Za-z]:)?[\\/]/.test(path);
  const segments = path.split(/[\\/]+/).filter((s) => s && s !== "." && s !== ".." && !/^[A-Za-z]:$/.test(s));
  return absolute ? segments.some((s) => SOURCE_ROOTS.includes(s)) : SOURCE_ROOTS.includes(segments[0] ?? "");
}

/**
 * An absolute source path from its first source root on, with forward slashes, so a report reads the same from any
 * machine and carries no build-machine folder or user name. Relative paths are already portable.
 */
export function portableSourcePath(path: string): string {
  if (!/^(?:[A-Za-z]:)?[\\/]/.test(path)) return path;
  const segments = path.split(/[\\/]+/).filter(Boolean);
  const root = segments.findIndex((s) => SOURCE_ROOTS.includes(s));
  return root < 0 ? path : segments.slice(root).join("/");
}

/** "Mount point added: '../../../MyGame/Plugins/Foo/Content/' mounted to '/Foo/'" names a mount the log will use. */
export function mountPointOf(line: string): string | null {
  const m = /Mount point added: .* mounted to '(\/[\w-]+\/)'/.exec(line);
  return m?.[1] ?? null;
}
