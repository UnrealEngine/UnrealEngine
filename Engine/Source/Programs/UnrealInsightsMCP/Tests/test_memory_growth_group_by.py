"""trace_memory_growth's group_by, sort_by, top_groups_n, max_frames, include_lifetime and wait_for_symbols_ms: a malformed
value of any of them, or a wait over 60000 ms, is a -32602 error, also with no trace loaded; the defaults keep the
answer's key set and values; group_by root_heap and callstack add up to the same totals as the tags, sorted by bytes or
count, with each callstack group's top tag (the tag that holds most of the group's bytes) and at most
max_frames frames of module, function, file and line; the top allocations' callstacks give the same function or
address for each frame as the callstack groups, never "Unknown", and the warnings count the frames left as addresses;
include_lifetime's histograms add up to the freed allocations (all in the same frame for a trace with no game frames),
with rule AafB every allocation is freed in the window, and windows just under and just over each time bucket's lower
bound put every lifetime on the right side of it; symbols_pending is reported for callstack groups and when frames were
waited for. Needs UIMCP_TEST_MEMORY_TRACE for every section but the first."""
import copy
import json
import re

from common import (MEMORY_TRACE, Proxy, check, env_for, fresh_state, has_failures, have_trace, info, need, report,
                    require_exe, section, skip)

require_exe()

LEGACY_KEYS = {"rule", "time_a", "time_b", "time_c", "time_d", "total_growth_bytes", "alloc_count_grown", "warnings", "tags"}
FRAME_BUCKETS = ["same_frame", "frames_1_to_10", "frames_over_10"]
TIME_BUCKETS = ["under_1ms", "1ms_to_10ms", "10ms_to_100ms", "100ms_to_1s", "over_1s"]
LIFETIME_BOUNDS = [0.001, 0.01, 0.1, 1.0]  # the lower bounds of the time buckets but the first, in seconds
WINDOW_MOVES = 32  # the most windows tried for each bound and rule
ALL = 2**31 - 1  # top_groups_n or top_tags_n with no cap: the largest value they take
# The windows of the bucket checks, as a share of each bound: just under it (rule AafB) and just over it (rule aABf).
UNDER_BOUND, OVER_BOUND = 0.99, 1.01
# The longest wait for the symbol resolver before the answers that are compared with their callstacks.
SYMBOLS_WAIT_MS = 60000
# The largest callstack groups whose frames (all of them: a callstack has at most 255) are compared with the callstacks
# of the top allocations.
COMPARED_GROUPS = 50
ADDRESS = re.compile("0x[0-9a-f]{16}")  # a frame whose symbol is not resolved


def growth(proxy, rid, args):
    """trace_memory_growth through call_tool (the tool-search default): its JSON result, {"error": ...} for a tool error,
    or the raw response for a protocol error."""
    return proxy.tool_result(rid, "call_tool", {"toolset_name": "trace-memory", "tool_name": "trace_memory_growth",
                                                "arguments": dict(args, timeout_ms=900000)}, timeout=900)


def protocol_error(result):
    """The code of a protocol error response (-32602 for invalid params), or None."""
    err = result.get("error") if isinstance(result, dict) else None
    return err.get("code") if isinstance(err, dict) else None


def descending(values):
    return values == sorted(values, reverse=True)


def without_frames(answer):
    """The answer without the text that the symbol resolver changes while it works: the callstacks of the top allocations
    and the warnings (which count the frames resolved)."""
    stripped = copy.deepcopy(answer)
    stripped.pop("warnings", None)
    for tag in stripped.get("tags", []):
        for alloc in tag.get("top_allocations", []):
            alloc.pop("callstack", None)
    return stripped


section("malformed new options are -32602 errors before any trace is loaded; a well-formed call then reports no trace")
state = fresh_state("memory_growth_group_by")
p = Proxy(env_for(state, "growth-group-by"), mode_args=())
window = {"time_a": 0, "time_b": 1}
codes = [protocol_error(growth(p, 100 + i, dict(window, **bad))) for i, bad in enumerate((
    {"group_by": "module"}, {"group_by": 3}, {"sort_by": "size"}, {"top_groups_n": "ten"}, {"max_frames": 1.5},
    {"include_lifetime": "yes"}, {"wait_for_symbols_ms": -1}, {"wait_for_symbols_ms": 60001}))]
check(codes == [-32602] * 8, f"an unknown group_by or sort_by, a group_by that is not a string, a fractional or textual count, "
                             f"a non-boolean include_lifetime and a negative wait or one over 60000 ms are -32602 errors "
                             f"({codes})")
check("No trace loaded" in json.dumps(growth(p, 110, dict(window, group_by="callstack", include_lifetime=True))),
      "a well-formed call with the new options then reports that no trace is loaded")

if not have_trace(MEMORY_TRACE):
    p.close()
    if has_failures():
        report()
    skip("set UIMCP_TEST_MEMORY_TRACE to a trace with memory events for the sections with a trace")

section("the defaults keep the answer: the same keys and values as before, also with the defaults spelled out")
opened = p.tool_result(1, "trace_open", {"file_path": MEMORY_TRACE, "include_memory": True}, timeout=1800)
need(isinstance(opened, dict) and opened.get("status") == "ok", f"the trace opened with memory analysis ({str(opened)[:120]})")
duration = need(opened.get("duration_seconds"), f"the trace has a duration ({opened.get('duration_seconds')})")
window = {"time_a": round(duration / 4, 3), "time_b": round(duration * 3 / 4, 3)}
# The symbol resolver may still be at work, and a frame it resolves between two calls changes their callstacks. Wait for
# the frames of this query first; if some are still pending after that, compare the two answers without their frames.
waited = growth(p, 2, dict(window, wait_for_symbols_ms=SYMBOLS_WAIT_MS))
need("error" not in waited, f"the growth query answered ({str(waited)[:160]})")
pending = waited.get("symbols_pending")
check(isinstance(pending, int) and pending >= 0 and set(waited) == LEGACY_KEYS | {"symbols_pending"},
      f"wait_for_symbols_ms adds symbols_pending to the existing keys ({pending} pending; "
      f"{sorted(set(waited) ^ (LEGACY_KEYS | {'symbols_pending'}))} differ)")
check(pending == 0 or any("symbols_pending" in w for w in waited.get("warnings", [])),
      "frames still pending after the wait come with a warning")
plain = growth(p, 3, window)
need("error" not in plain, f"the default growth query answered ({str(plain)[:160]})")
check(set(plain) == LEGACY_KEYS, f"the default answer has exactly the existing keys ({sorted(set(plain) ^ LEGACY_KEYS)} differ)")
spelled = growth(p, 4, dict(window, group_by="tag", sort_by="bytes", include_lifetime=False, wait_for_symbols_ms=0,
                            top_groups_n=7, max_frames=3))
if pending == 0:
    check(spelled == plain, "group_by tag, sort_by bytes, no lifetime and no wait give the same answer; top_groups_n and "
                            "max_frames do not touch the tags")
else:
    info(f"skipped: the callstacks of the two answers are not compared ({pending} frames still pending symbol resolution)")
    check(without_frames(spelled) == without_frames(plain),
          "group_by tag, sort_by bytes, no lifetime and no wait give the same answer but for the frames; top_groups_n and "
          "max_frames do not touch the tags")
waited.pop("symbols_pending", None)
check(without_frames(waited) == without_frames(plain), "and the answer after the wait has the same tags and allocations")
total, count = plain["total_growth_bytes"], plain["alloc_count_grown"]
need(count > 0, f"the window has growth to group ({count} allocations)")

section("group_by root_heap: one group per root heap, adding up to the tags' totals")
heaps = growth(p, 5, dict(window, group_by="root_heap", top_groups_n=ALL))
groups = heaps.get("groups", [])
check("tags" not in heaps and heaps.get("group_by") == "root_heap" and heaps.get("group_count") == len(groups) > 0,
      f"groups replace tags, with group_by and group_count ({heaps.get('group_count')} groups)")
check("symbols_pending" not in heaps and "lifetime" not in heaps and all("lifetime" not in g and "frames" not in g for g in groups),
      "with no frames, no lifetime and no symbols_pending unless asked for")
check(heaps.get("total_growth_bytes") == total and heaps.get("alloc_count_grown") == count
      and sum(g["bytes"] for g in groups) == total and sum(g["alloc_count"] for g in groups) == count,
      f"the root heaps add up to the same {total} bytes and {count} allocations")
check(all(g.get("name") and g.get("key", "").isdigit() for g in groups) and descending([g["bytes"] for g in groups]),
      f"each heap has a name and a numeric key, largest first ({[g.get('name') for g in groups][:5]})")
one_heap = growth(p, 6, dict(window, group_by="root_heap", top_groups_n=1))
check(one_heap.get("groups") == groups[:1] and one_heap.get("group_count") == len(groups),
      "top_groups_n keeps the largest groups, group_count still counting them all")

section("group_by callstack: the top groups, sorted by bytes or count, with top_tag and at most max_frames frames")
every_stack = growth(p, 7, dict(window, group_by="callstack", top_groups_n=ALL, max_frames=1))
every_group = every_stack.get("groups", [])
check(every_stack.get("group_count") == len(every_group) > 0
      and sum(g["bytes"] for g in every_group) == total and sum(g["alloc_count"] for g in every_group) == count,
      f"all the callstacks add up to the same totals ({len(every_group)} callstacks)")
stacks = growth(p, 8, dict(window, group_by="callstack", top_groups_n=20, max_frames=5))
groups = stacks.get("groups", [])
check(stacks.get("group_by") == "callstack" and 0 < len(groups) <= 20 and stacks.get("group_count") == len(every_group),
      f"at most top_groups_n groups of group_count ({len(groups)} of {stacks.get('group_count')})")
check(stacks.get("total_growth_bytes") == total and sum(g["bytes"] for g in groups) <= total,
      f"the same total, of which the groups hold part ({sum(g['bytes'] for g in groups)} of {total} bytes)")
check(descending([g["bytes"] for g in groups])
      and [(g["key"], g["bytes"], g["alloc_count"]) for g in groups]
      == [(g["key"], g["bytes"], g["alloc_count"]) for g in every_group[:len(groups)]],
      "largest first by bytes, the same groups as the first of all the callstacks")
check(all(g.get("key") == str(g.get("callstack_id")) and isinstance(g.get("top_tag"), str) for g in groups),
      "each group's key is its callstack_id, with its top_tag")
frames = [f for g in groups for f in g.get("frames", [])]
# A capture without the callstack channel (-trace=memory_light) has no callstacks: all its allocations are in one group.
if every_group and all(g.get("callstack_id") == 0 for g in every_group):
    info("the trace has no callstacks (no callstack channel): the frame checks are limited to that case")
    check(len(every_group) == 1 and not frames and groups[:1] and groups[0].get("name") == "(no callstack)",
          "with no callstacks, one group, named (no callstack), with no frames")
else:
    check(all(len(g.get("frames", [])) <= 5 for g in groups) and frames
          and all(set(f) == {"module", "function", "file", "line"} and f["function"] for f in frames),
          f"at most 5 frames per group, each with module, function, file and line ({len(frames)} frames)")
    check(all(g["name"] == g["frames"][0]["function"] for g in groups if g.get("frames")),
          "a group with frames is named after its first frame's function")
check(isinstance(stacks.get("symbols_pending"), int) and stacks["symbols_pending"] >= 0,
      f"symbols_pending is reported for callstack groups ({stacks.get('symbols_pending')})")
all_tags = growth(p, 9, dict(window, top_tags_n=ALL, top_callstacks_per_tag_n=1)).get("tags", [])
tag_names = {t["tag_path"] for t in all_tags}
check(tag_names and all(g["top_tag"] in tag_names for g in groups),
      "each group's top_tag is one of the tags of the same query")
by_count = growth(p, 10, dict(window, group_by="callstack", sort_by="count", top_groups_n=20))
counts = [g["alloc_count"] for g in by_count.get("groups", [])]
check(counts and descending(counts) and counts[0] == max(g["alloc_count"] for g in every_group),
      f"sort_by count lists the groups by allocation count ({counts[:5]})")
tags_by_count = growth(p, 11, dict(window, sort_by="count")).get("tags", [])
check(tags_by_count and descending([t["alloc_count"] for t in tags_by_count]),
      f"and orders the tags by count too ({len(tags_by_count)} tags)")
largest_tag = need(max(plain["tags"], key=lambda t: t["bytes"], default=None), "the default answer has a tag")
filtered = growth(p, 12, dict(window, group_by="callstack", tag_filter=largest_tag["tag_path"], top_groups_n=ALL, max_frames=1))
check(0 < filtered.get("total_growth_bytes", 0) <= total
      and filtered["total_growth_bytes"] == growth(p, 13, dict(window, tag_filter=largest_tag["tag_path"])).get("total_growth_bytes")
      and sum(g["bytes"] for g in filtered.get("groups", [])) == filtered["total_growth_bytes"],
      f"tag_filter applies to the callstack groups as it does to the tags ({filtered.get('total_growth_bytes')} bytes)")
# tag_filter matches part of a tag path, ignoring case, so its answer for a path also holds the tags whose longer path
# contains it: a path's own bytes are its answer less the own bytes of each of those paths. Tags whose paths differ
# only in case count as one path. No tag holds more of a group than its own total, so of the other paths only those
# larger than the top tag's share of the group can hold more of it; they are queried largest first, until the bytes
# of the group left to the others are no more than the top tag's share, so every group is checked against every tag.
path_totals = {}
for t in all_tags:
    path_totals[t["tag_path"].lower()] = path_totals.get(t["tag_path"].lower(), 0) + t["bytes"]
group_bytes_by_filter, group_bytes_by_path = {}, {}


def filtered_group_bytes(path):
    """The bytes of each callstack group, by key, under the tags whose path contains `path` (one query per path)."""
    if path not in group_bytes_by_filter:
        answer = growth(p, 200 + len(group_bytes_by_filter),
                        dict(window, group_by="callstack", tag_filter=path, top_groups_n=ALL, max_frames=1))
        need("error" not in answer, f"the callstack groups with tag_filter {path} answered ({str(answer)[:160]})")
        group_bytes_by_filter[path] = {g["key"]: g["bytes"] for g in answer.get("groups", [])}
    return group_bytes_by_filter[path]


def own_group_bytes(path):
    """The bytes of each callstack group, by key, under the tags whose path is `path` (lowercase)."""
    if path not in group_bytes_by_path:
        own = dict(filtered_group_bytes(path))
        for longer in path_totals:
            if longer != path and path in longer:
                for key, size in own_group_bytes(longer).items():
                    own[key] = own.get(key, 0) - size
        group_bytes_by_path[path] = own
    return group_bytes_by_path[path]


wrong = []
for g in groups:
    top = g["top_tag"].lower()
    held = own_group_bytes(top).get(g["key"], 0)
    if not 0 < held <= g["bytes"]:
        wrong.append((g["key"], g["top_tag"], held))
    rest = g["bytes"] - held  # the group's bytes under the paths not queried yet
    larger = sorted((path for path, size in path_totals.items() if path != top and size > held),
                    key=lambda path: -path_totals[path])
    for path in larger:
        if rest <= held:
            break
        share = own_group_bytes(path).get(g["key"], 0)
        rest -= share
        if not 0 <= share <= held:
            wrong.append((g["key"], path, share))
check(not wrong, f"no tag holds more of a group's bytes than its top_tag ({len(groups)} groups, "
                 f"{len(group_bytes_by_filter)} queries; {wrong[:3]})")

section("the top allocations' callstacks: each frame's function or address, as in the callstack groups")
# A frame is named after its symbol only once the symbol is resolved: the symbol resolvers name a symbol they could not
# resolve "Unknown" (debug info missing or not matching the binary, or no symbol found for the address), and such a
# frame gives its address.
if all(g.get("callstack_id") == 0 for g in every_group):
    info("skipped: the trace has no callstacks")
else:
    deep = growth(p, 16, dict(window, group_by="callstack", top_groups_n=COMPARED_GROUPS, max_frames=255,
                              wait_for_symbols_ms=SYMBOLS_WAIT_MS))
    tagged = growth(p, 17, dict(window, top_tags_n=ALL, top_callstacks_per_tag_n=5,
                                wait_for_symbols_ms=SYMBOLS_WAIT_MS))
    need("error" not in deep and "error" not in tagged,
         f"the callstack groups and the tags answered ({str(deep)[:120]}; {str(tagged)[:120]})")
    allocs = [a for t in tagged.get("tags", []) for a in t.get("top_allocations", []) if a.get("callstack_id")]
    stack_frames = [f for a in allocs for f in a.get("callstack", [])]
    addresses = sum(bool(ADDRESS.fullmatch(f)) for f in stack_frames)
    if not allocs:
        info("skipped: none of the top allocations has a callstack")
    else:
        check("Unknown" not in stack_frames and all(stack_frames),
              f"no frame of the top allocations' callstacks is named Unknown ({len(stack_frames)} frames of "
              f"{len(allocs)} allocations, {addresses} of them addresses)")
        functions = {g["callstack_id"]: [f["function"] for f in g.get("frames", [])] for g in deep.get("groups", [])}
        compared = [a for a in allocs if a["callstack_id"] in functions]
        if deep.get("symbols_pending") or tagged.get("symbols_pending"):
            info(f"skipped: the callstacks are not compared with the groups' frames ({deep.get('symbols_pending')} "
                 f"and {tagged.get('symbols_pending')} frames still pending symbol resolution)")
        elif not compared:
            info(f"skipped: none of the top allocations' callstacks is one of the {COMPARED_GROUPS} largest groups")
        else:
            differ = sorted({a["callstack_id"] for a in compared if a.get("callstack") != functions[a["callstack_id"]]})
            check(not differ,
                  f"each frame is the function of the same frame of its callstack group ({len(compared)} allocations "
                  f"in the {COMPARED_GROUPS} largest groups; {len(differ)} callstacks differ: {differ[:3]})")
        if tagged.get("symbols_pending"):
            info(f"skipped: the warnings are not checked ({tagged.get('symbols_pending')} frames still pending "
                 f"symbol resolution)")
        else:
            warnings = tagged.get("warnings", [])
            named = len(stack_frames) - addresses
            if addresses and named:
                expected = f"{named} frames named, {addresses} frames remain as raw addresses"
            elif addresses:
                expected = "no callstack frames resolved to symbols"
            else:
                expected = None
            check(any(expected in w for w in warnings) if expected else not any("symbol" in w for w in warnings),
                  f"the warnings count the frames left as addresses ({addresses} of {len(stack_frames)}; {warnings})")

section("include_lifetime with rule AafB: every allocation is freed in the window, and the buckets add up")
short = growth(p, 14, dict(window, rule="AafB", include_lifetime=True))
life = short.get("lifetime", {})
need(life, f"the lifetime object is there ({str(short)[:160]})")
check(life.get("freed_count") == short.get("alloc_count_grown") and life.get("freed_bytes") == short.get("total_growth_bytes")
      and life.get("never_freed_count") == 0,
      f"every short-living allocation is freed ({life.get('freed_count')} of {short.get('alloc_count_grown')})")
for kind, names in (("frames", FRAME_BUCKETS), ("time", TIME_BUCKETS)):
    buckets = life.get(kind, {})
    check(set(buckets) == set(names) and sum(buckets[n]["count"] for n in names) == life.get("freed_count")
          and sum(buckets[n]["bytes"] for n in names) == life.get("freed_bytes"),
          f"the {kind} buckets add up to the freed allocations ({[buckets.get(n, {}).get('count') for n in names]})")
check(abs(life.get("window_seconds", 0) - (short["time_b"] - short["time_a"])) < 0.01,
      f"window_seconds gives the window's length ({life.get('window_seconds')} s)")
# A capture without the frame channel (-trace=memory alone) has no game frames: the server then says so, and counts every
# freed allocation in the same frame.
if any("no game frames" in w for w in short.get("warnings", [])):
    info("the trace has no game frames (no frame channel): the frame checks are limited to that case")
    check(life.get("window_frames") == 0 and life.get("frames", {}).get("same_frame", {}).get("count") == life.get("freed_count"),
          "with no game frames, window_frames is 0 and every freed allocation is in same_frame")
else:
    check(isinstance(life.get("window_frames"), int) and life["window_frames"] > 0,
          f"window_frames gives the window's length in game frames ({life.get('window_frames')} frames)")
tag_lives = [t.get("lifetime", {}) for t in short.get("tags", [])]
check(tag_lives and all(sum(t.get(n, 0) for n in FRAME_BUCKETS) == t.get("freed_count") for t in tag_lives)
      and sum(t.get("freed_count", 0) for t in tag_lives) <= life["freed_count"],
      "each tag's frame buckets add up to its freed allocations")
check(all(t.get("freed_count") == tag.get("alloc_count") for t, tag in zip(tag_lives, short.get("tags", []))),
      "and every allocation of each tag is freed")

section("include_lifetime's buckets: windows just under and just over each time bucket's lower bound")
# The sums above check the buckets' totals, not which bucket each allocation goes to. Rule AafB over a window finds
# allocations that live no longer than the window, and rule aABf (alive over the whole window) ones that live at
# least as long: a window just under a bucket's lower bound puts every lifetime below it, and one just over puts every
# freed lifetime above it. An allocation of rule AafB spans only the game frames that start in its window; one of
# rule aABf spans all of them, but for one that starts at time_a itself. An allocation takes the time of the trace's
# last memory marker (one per 4096 memory events), so a short window can hold none: the window moves on by its own
# length, up to WINDOW_MOVES times, until it has a freed allocation. It stops at the trace's end: the server clamps a
# window to the trace, which would shorten it.
mid = round(duration / 2, 3)
rid = 40
for i, bound in enumerate(LIFETIME_BOUNDS):
    for rule, span in (("AafB", bound * UNDER_BOUND), ("aABf", bound * OVER_BOUND)):
        freed = 0
        for move in range(WINDOW_MOVES):
            start = round(mid + move * span, 6)
            if start + span > duration:
                break
            rid += 1
            answer = growth(p, rid, {"time_a": start, "time_b": round(start + span, 6), "rule": rule,
                                     "include_lifetime": True})
            need("error" not in answer and "lifetime" in answer,
                 f"the {rule} query over {span:g} s answered ({str(answer)[:160]})")
            if "window clamped to trace bounds" in answer.get("warnings", []):
                break
            bucket_life = answer["lifetime"]
            freed = bucket_life.get("freed_count", 0)
            if freed:
                break
        if not freed:
            info(f"skipped: no allocation of rule {rule} over {span:g} s from {mid} s to the trace's end, or in "
                 f"{WINDOW_MOVES} windows, is freed within the trace")
            continue
        times = [bucket_life.get("time", {}).get(n, {}).get("count", 0) for n in TIME_BUCKETS]
        frame_counts = {n: bucket_life.get("frames", {}).get(n, {}).get("count", 0) for n in FRAME_BUCKETS}
        below, above = sum(times[:i + 1]), sum(times[i + 1:])
        check(sum(times) == freed and (above == 0 if rule == "AafB" else below == 0),
              f"rule {rule} over {span:g} s puts every freed lifetime {'under' if rule == 'AafB' else 'over'} "
              f"{bound:g} s ({times})")
        starts = bucket_life.get("window_frames")
        if not isinstance(starts, int):
            check(False, f"window_frames is a count ({starts})")
        elif rule == "AafB" and starts == 0:
            check(frame_counts["same_frame"] == freed,
                  "and with no game frame starting in the window, every allocation is freed in the frame it began in")
        elif rule == "AafB" and starts < 10:
            check(frame_counts["frames_over_10"] == 0,
                  f"and with {starts} game frame starts in the window, none spans more than 10 frames")
        elif rule == "aABf" and starts >= 12:
            check(frame_counts["frames_over_10"] == freed,
                  f"and with {starts} game frame starts in the window, every one spans more than 10 frames")
        elif rule == "aABf" and starts >= 2:
            check(frame_counts["same_frame"] == 0,
                  f"and with {starts} game frame starts in the window, none is freed in the frame it began in")

section("include_lifetime on growth, per callstack group; symbols_pending after a wait")
grown = growth(p, 15, dict(window, group_by="callstack", include_lifetime=True, wait_for_symbols_ms=2000, top_groups_n=10))
life = grown.get("lifetime", {})
check(life.get("freed_count", -1) + life.get("never_freed_count", -1) == grown.get("alloc_count_grown") == count,
      f"freed and never-freed allocations add up to the growth ({life.get('freed_count')} + {life.get('never_freed_count')})")
grown_groups = grown.get("groups", [])
check(grown_groups and all(set(g.get("lifetime", {})) == {"freed_count", "avg_lifetime_seconds", *FRAME_BUCKETS}
                           for g in grown_groups)
      and all(g["lifetime"]["freed_count"] <= g["alloc_count"] for g in grown_groups),
      "each group carries its lifetime summary, with no more freed allocations than it has")
check(isinstance(grown.get("symbols_pending"), int)
      and (grown["symbols_pending"] == 0 or any("symbols_pending" in w for w in grown.get("warnings", []))),
      f"symbols_pending is reported, with a warning if frames are still pending ({grown.get('symbols_pending')})")
p.close()

report()
