// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

"use strict";

const state = {
	currentChangeNumber: -1,
	// Changelists synced as a one-off ("Sync (Just This Change)"), and every changelist this workspace has
	// been synced to. Both get a marker in the icon column, as they do in the WinForms client.
	additionalChangeNumbers: new Set(),
	syncedChangeNumbers: new Set(),
	stream: null,
	hordeUrl: null,
	selectedChange: null,
	changes: [],
	// Rows asked for. Grows by a page when the list is scrolled to the bottom.
	requestedCount: 50,
	loadingMore: false,
	exhausted: false,
	// The server's snapshot version last rendered. Sent back on every poll so an unchanged one returns no
	// rows at all, and the list is left alone rather than rebuilt.
	version: null,
	// The day the last rendered row fell on, so paged-in rows continue the date headings.
	lastDayKey: null,
	badgeConfig: { badgeGroups: [], serviceBadges: [], descriptionBadges: [] },
	jobPollTimer: null,
	changePollTimer: null,
	// The build id the server reported when this page loaded. A later poll reporting a different one means
	// the server was rebuilt and restarted under us, so the page reloads to match it.
	serverBuild: null,
	// Bumped on every project switch. A reply that comes back carrying an older value was asked for on
	// behalf of the project we have since left, so it is dropped rather than drawn.
	projectEpoch: 0,
	// Whether any project is open at all. False on a first run, before anything has been initialised: the
	// window shows the + button and nothing else, and nothing is polled.
	hasProject: true,
	// Whether the server says a Perforce pass is running, so an empty list can say which kind of empty
	// it is. Starts true: the first pass is already under way when the page loads.
	refreshing: true,
	// Set while a fetch is in flight, so overlapping polls do not race each other onto the list.
	fetchingChanges: false
};

function formatTime(iso) {
	const date = new Date(iso);
	if (Number.isNaN(date.getTime())) {
		return "";
	}
	// 24-hour, as the WinForms Time column shows it - and it fits the narrow default width.
	return date.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", hour12: false });
}

// The heading the WinForms client puts above each day's changes: BuildList_FindOrAddGroup formats the
// change's display time with "D", the long date pattern.
function formatDate(iso) {
	const date = new Date(iso);
	if (Number.isNaN(date.getTime())) {
		return "";
	}
	return date.toLocaleDateString([], { weekday: "long", year: "numeric", month: "long", day: "numeric" });
}

// Identifies the day a change belongs to, for deciding where a heading goes.
function dayKey(iso) {
	const date = new Date(iso);
	return Number.isNaN(date.getTime()) ? "" : date.toDateString();
}

function el(tag, className, text) {
	const node = document.createElement(tag);
	if (className) {
		node.className = className;
	}
	if (text !== undefined && text !== null) {
		node.textContent = text;
	}
	return node;
}

function cell(className) {
	return el("div", "cell " + className);
}

// Text must sit in an inline child: text-overflow does nothing on the flex cell itself.
function textCell(className, text) {
	const node = cell(className);
	const span = el("span", "text", text === undefined || text === null ? "" : String(text));
	if (text) {
		span.title = String(text);
	}
	node.appendChild(span);
	return node;
}

function typeBadge(type) {
	return el("span", "badge " + type.toLowerCase(), type);
}

// Badge state -> the colour classes derived from GetBuildBadgeColor in WorkspaceControl.cs.
// Labels collapse to a single character like the WinForms client, so many badges fit the CIS column.
function badgeLabel(name) {
	const match = /[A-Za-z0-9]/.exec(name || "");
	return match ? match[0].toUpperCase() : "?";
}

// The CIS column is a set of fixed slots, as in the WinForms client (_badgeNameAndGroupPairs): every name in
// +BadgeGroups, plus every other non-service badge any listed change reports, ordered by group and then by
// name. Each row draws every slot, so a badge sits in the same place on every row and a change without a
// result leaves a gap instead of shifting the rest. Names the config does not mention form a last group.
function badgeSlots() {
	const groups = state.badgeConfig.badgeGroups || [];
	const services = new Set((state.badgeConfig.serviceBadges || []).map((x) => x.toLowerCase()));
	const slots = new Map();
	const addSlot = (name, group) => {
		const key = name.toLowerCase();
		if (!services.has(key) && !slots.has(key)) {
			slots.set(key, { name: name, key: key, group: group });
		}
	};
	for (let g = 0; g < groups.length; g++) {
		for (const name of groups[g]) {
			addSlot(name, g);
		}
	}
	for (const change of state.changes) {
		for (const badge of change.badges || []) {
			addSlot(badge.name || "", groups.length);
		}
	}
	return Array.from(slots.values()).sort((a, b) => (a.group - b.group) || a.name.localeCompare(b.name));
}

// Splits one change's badges into the RoboMerge (service) badges and its CIS slots. A slot the change has no
// result for comes back with badge: null.
function orderBadges(badges, slots) {
	const services = new Set((state.badgeConfig.serviceBadges || []).map((x) => x.toLowerCase()));
	const service = badges.filter((badge) => services.has((badge.name || "").toLowerCase()));
	const byName = new Map();
	for (const badge of badges) {
		byName.set((badge.name || "").toLowerCase(), badge);
	}
	const cis = slots.map((slot) => ({ slot: slot, group: slot.group, badge: byName.get(slot.key) || null }));
	return { cis: cis, service: service };
}

// .NET patterns use inline (?i); JS needs it as a flag. ^ should match line starts in a multi-line
// description, so add 'm' too.
function compilePattern(pattern) {
	try {
		let flags = "m";
		let body = pattern;
		if (body.startsWith("(?i)")) {
			body = body.slice(4);
			flags += "i";
		}
		return new RegExp(body, flags);
	} catch (err) {
		return null;
	}
}

function expandBadgeName(name, match) {
	return name.replace(/\$(\*|[0-9])/g, (whole, token) => {
		if (token === "*") {
			// UGS substitutes $* with the capture, not the whole match (WorkspaceControl.cs:3207), so
			// "#rb jane.doe" renders as "jane.doe".
			for (let i = 1; i < match.length; i++) {
				if (match[i]) {
					return match[i];
				}
			}
			return match[0];
		}
		const value = match[Number(token)];
		return value === undefined ? "" : value;
	});
}

// +DescriptionBadges from config: regex over the description, drawn as coloured chips after the text.
function descriptionBadges(fullDescription) {
	const results = [];
	if (!fullDescription) {
		return results;
	}
	const seen = new Set();
	for (const config of state.badgeConfig.descriptionBadges || []) {
		const regex = compilePattern(config.pattern);
		if (!regex) {
			continue;
		}
		const match = regex.exec(fullDescription);
		if (!match) {
			continue;
		}
		const label = expandBadgeName(config.name || "", match).trim();
		const key = label + "|" + (config.group || "");
		if (label.length === 0 || seen.has(key)) {
			continue;
		}
		seen.add(key);

		const node = el("span", "badge descbadge", label);
		if (config.color) {
			node.style.background = config.color;
			node.style.color = "#000";
		}
		node.title = (config.group ? config.group + ": " : "") + label;
		if (config.url) {
			const url = expandBadgeName(config.url, match);
			node.classList.add("link");
			node.addEventListener("click", (event) => {
				event.stopPropagation();
				window.open(url, "_blank");
			});
		}
		results.push(node);
	}
	return results;
}

// An empty slot keeps the width of a real badge, so the badges after it stay aligned with the other rows.
function emptyBadge(slot) {
	return el("span", "badge compact placeholder", badgeLabel(slot.name));
}

function buildBadge(badge) {
	const stateClass = (badge.state || "").toLowerCase();
	const node = el("span", "badge compact " + (stateClass || "skipped"), badgeLabel(badge.name));
	node.title = badge.name + ": " + (badge.state || "unknown");
	if (badge.url) {
		node.classList.add("link");
		node.addEventListener("click", (event) => {
			event.stopPropagation();
			window.open(badge.url, "_blank");
		});
	}
	return node;
}

function clearRows() {
	// Keep the header row; it is part of the same grid.
	for (const node of document.querySelectorAll("#buildlist .row:not(.header), #buildlist .message, #buildlist .daterow")) {
		node.remove();
	}
}

// Aggregate the CIS badge states into one dot, so a change reads at a glance.
function stateDot(change) {
	const badges = change.badges || [];
	let cls = "unknown";
	let title = "No CIS results";

	// EventSummary.Verdict equivalent: human reviews win over CIS, and investigation forces bad.
	if (change.investigating) {
		const dot = el("span", "statedot bad");
		dot.title = "Under investigation";
		return dot;
	}
	if (change.verdict) {
		const map = { good: "Marked good by reviewers", bad: "Marked bad by reviewers", mixed: "Mixed reviews" };
		const dot = el("span", "statedot " + change.verdict);
		dot.title = map[change.verdict] || change.verdict;
		return dot;
	}

	if (badges.length > 0) {
		const states = badges.map((b) => (b.state || "").toLowerCase());
		if (states.includes("failure")) {
			cls = "bad";
			title = "One or more CIS jobs failed";
		} else if (states.includes("warning")) {
			cls = "mixed";
			title = "CIS finished with warnings";
		} else if (states.includes("starting")) {
			cls = "starting";
			title = "CIS still running";
		} else if (states.every((s) => s === "success" || s === "skipped")) {
			cls = "good";
			title = "All CIS jobs passed";
		}
	}
	const dot = el("span", "statedot " + cls);
	dot.title = title;
	return dot;
}

/*
 * The marker slot in front of the state dot, following the WinForms icon column (WorkspaceControl.cs):
 * PreviousSyncIcon - a circled arrow - for the changelist the workspace is on and for anything this user
 * has synced before, and AdditionalSyncIcon - a circled plus - for changelists taken on their own with
 * "Sync (Just This Change)".
 */
function applySyncMarker(slot, change) {
	slot.className = "syncslot";
	slot.textContent = "";
	slot.removeAttribute("title");

	if (change.number === state.currentChangeNumber) {
		slot.classList.add("arrow");
		slot.textContent = "▶";
		slot.title = "Currently synced changelist";
	} else if (state.additionalChangeNumbers.has(change.number)) {
		slot.classList.add("plus");
		slot.textContent = "+";
		slot.title = "Synced on its own";
	} else if (state.syncedChangeNumbers.has(change.number)) {
		slot.classList.add("arrow");
		slot.textContent = "▶";
		slot.title = "Previously synced in this workspace";
	} else if (change.starred) {
		slot.textContent = "★";
		slot.title = "Starred";
	}
}

function renderRows(changes) {
	const container = document.getElementById("buildlist");
	clearRows();
	// Each page continues from the last heading written, so reset it when the list is rebuilt.
	state.lastDayKey = null;

	if (changes.length === 0) {
		// An empty list means two different things: a pass that found nothing, or one still running - which
		// is what a cold start and the moment after a project switch both look like.
		container.appendChild(el("div", "message", state.refreshing
			? "Querying Perforce…"
			: "No submitted changes found for this workspace."));
		return;
	}

	appendRows(changes);
}

function appendRows(changes) {
	const container = document.getElementById("buildlist");
	const slots = badgeSlots();
	for (const change of changes) {
		// A heading whenever the changes cross into another day, like the WinForms list's groups. The list
		// runs newest first, so the headings count backwards.
		const key = dayKey(change.time);
		if (key && key !== state.lastDayKey) {
			state.lastDayKey = key;
			container.appendChild(el("div", "daterow", formatDate(change.time)));
		}

		const row = el("div", "row");
		row.dataset.change = change.number;
		if (change.number === state.currentChangeNumber) {
			row.classList.add("synced");
		}

		// Two slots, like the WinForms icon column: the marker slot always occupies its width (see
		// WorkspaceControl.cs, where minX advances unconditionally) so the dots line up in one column.
		const icon = cell("col-icon");
		const slot = el("span", "syncslot");
		applySyncMarker(slot, change);
		icon.appendChild(slot);
		icon.appendChild(stateDot(change));
		row.appendChild(icon);

		// The Type column is the only thing that needs a 'p4 describe', so the server sends rows without it
		// and fills it in on a later poll. A placeholder keeps the column from jumping around as it arrives.
		const type = cell("col-type");
		if (change.types) {
			for (const t of change.types) {
				type.appendChild(typeBadge(t));
			}
		} else {
			const pending = el("span", "badge pending", " ");
			pending.title = "Still reading the changelist contents";
			type.appendChild(pending);
		}
		row.appendChild(type);

		row.appendChild(textCell("col-change", change.number));
		row.appendChild(textCell("col-time", formatTime(change.time)));
		row.appendChild(textCell("col-author", change.author));
		const descriptionCell = textCell("col-description", change.description);
		for (const chip of descriptionBadges(change.fullDescription)) {
			descriptionCell.appendChild(chip);
		}
		row.appendChild(descriptionCell);

		// Config decides the split: +ServiceBadges (RoboMerge) get their own column, everything else is
		// CIS, laid out in the shared slots with a gap between groups.
		const ordered = orderBadges(change.badges || [], slots);
		const roboCell = cell("col-robomerge");
		for (const badge of ordered.service) {
			roboCell.appendChild(buildBadge(badge));
		}
		const cisCell = cell("col-cis");
		let previousGroup = null;
		for (const entry of ordered.cis) {
			const node = entry.badge ? buildBadge(entry.badge) : emptyBadge(entry.slot);
			if (previousGroup !== null && entry.group !== previousGroup) {
				node.classList.add("groupstart");
			}
			cisCell.appendChild(node);
			previousGroup = entry.group;
		}
		row.appendChild(roboCell);
		row.appendChild(cisCell);

		const users = change.users || [];
		row.appendChild(textCell("col-status", users.length > 0
			? "Used by " + users.join(", ") + "."
			: "No current users."));
		row.appendChild(cell("col-filler"));

		row.addEventListener("click", () => selectRow(change.number));
		row.addEventListener("contextmenu", (event) => {
			event.preventDefault();
			selectRow(change.number);
			showContextMenu(event.clientX, event.clientY);
		});

		container.appendChild(row);
	}
}

function markSyncingRow(changeNumber, text) {
	for (const row of document.querySelectorAll("#buildlist .row:not(.header)")) {
		const isTarget = changeNumber !== null && Number(row.dataset.change) === changeNumber;
		row.classList.toggle("syncing", isTarget);
		const slot = row.querySelector(".syncslot");
		if (slot && isTarget) {
			slot.className = "syncslot arrow active";
			slot.textContent = "▶";
			slot.title = "Syncing this changelist";
		} else if (slot && slot.classList.contains("active")) {
			// Put back whatever the change's own state asks for, rather than clearing the slot: the row may
			// carry a marker of its own.
			const change = state.changes.find((x) => x.number === Number(row.dataset.change));
			applySyncMarker(slot, change || { number: Number(row.dataset.change) });
		}
		if (isTarget && text) {
			const status = row.querySelector(".col-status > .text");
			if (status) {
				status.textContent = text;
			}
		}
	}
}

function selectRow(changeNumber) {
	state.selectedChange = changeNumber;
	for (const row of document.querySelectorAll("#buildlist .row:not(.header)")) {
		row.classList.toggle("selected", Number(row.dataset.change) === changeNumber);
	}
}

function showContextMenu(x, y) {
	const menu = document.getElementById("contextmenu");
	menu.classList.remove("hidden");
	// Keep the menu inside the viewport.
	const rect = menu.getBoundingClientRect();
	menu.style.left = Math.min(x, window.innerWidth - rect.width - 4) + "px";
	menu.style.top = Math.min(y, window.innerHeight - rect.height - 4) + "px";
}

function hideContextMenu() {
	document.getElementById("contextmenu").classList.add("hidden");
}

function showError(message) {
	const container = document.getElementById("buildlist");
	clearRows();
	container.appendChild(el("div", "message error", message));
}

async function loadState() {
	const response = await fetch("api/state");
	if (!response.ok) {
		throw new Error("api/state returned " + response.status);
	}
	const info = await response.json();

	// The installer rebuilds and then restarts the server, which leaves this page running the html, css and
	// js of the previous build. The server reports which build it is, so a change means the assets in hand
	// are stale and the page reloads itself. Only ever reloads once per update: the new page takes the id it
	// is first given as its baseline, and a restart that did not follow a rebuild reports the same id.
	if (state.serverBuild === null) {
		state.serverBuild = info.serverBuild || null;
	} else if (info.serverBuild && info.serverBuild !== state.serverBuild) {
		window.location.reload();
		return;
	}

	state.currentChangeNumber = info.currentChangeNumber;
	state.additionalChangeNumbers = new Set(info.additionalChangeNumbers || []);
	state.syncedChangeNumbers = new Set(info.syncedChangeNumbers || []);
	state.stream = info.stream;
	state.hordeUrl = info.hordeUrl;

	// The tab strip is labelled by project, not by stream - see renderProjectTabs - so the stream is shown
	// here and in the tab's tooltip only.
	document.getElementById("headerstream").textContent = info.stream || "(no stream)";
	document.getElementById("headerproject").textContent = info.rootDir + info.projectPath;
	document.getElementById("headerworkspace").textContent = info.clientName;

	const submitTool = document.getElementById("toolsubmittool");
	submitTool.textContent = info.submitToolInstalled ? "Update SubmitTool" : "Install SubmitTool";
	submitTool.title = info.submitToolInstalled
		? "Fetch the latest Submit Tool and refresh its P4V entry"
		: "Download Submit Tool and add it to P4V's Tools menu";

	const horde = document.getElementById("headerhorde");
	if (info.hordeUrl) {
		horde.textContent = "Horde";
		horde.title = info.hordeUrl;
		// Assigned rather than added: this runs again on every refresh, and addEventListener would stack up
		// a handler per call and open a tab per refresh on the first click.
		horde.onclick = () => window.open(info.hordeUrl, "_blank");
	} else {
		horde.textContent = "No Horde configured";
		horde.classList.remove("link");
	}

	const syncedText = info.currentChangeNumber > 0
		? `Last synced to ${info.stream || "stream"} at changelist ${info.currentChangeNumber}.`
		: "Not currently synced.";
	document.getElementById("headersynced").textContent = syncedText;
	document.getElementById("syncstatus").textContent = syncedText;

	const statusLine = document.getElementById("headerstatus");
	statusLine.textContent = info.lastSyncMessage || "";
	statusLine.className = "line " + (info.lastSyncMessage ? "dim" : "");
}

async function loadBadgeConfig() {
	try {
		const response = await fetch("api/config");
		const body = await response.json();
		state.badgeConfig = body.badges || state.badgeConfig;
	} catch (err) {
		// Badges fall back to ungrouped rendering.
	}
}

const PAGE_SIZE = 50;

// How often to pick up new changelists and badge results. The server holds the list in memory and answers
// from it without touching Perforce, so an unchanged poll costs a couple of hundred bytes.
const CHANGE_POLL_INTERVAL_MS = 15000;

// Shows whether a background refresh is in flight, next to the stream name. Deliberately not a spinner over
// the list: the point is that the rows stay readable while the refresh happens.
function setRefreshIndicator(refreshing, note) {
	const indicator = document.getElementById("refreshstate");
	// The text stays put and only the opacity changes, so the header line does not reflow - and wrap
	// differently - every time a background pass starts or finishes.
	state.refreshing = !!refreshing;
	indicator.classList.toggle("busy", !!refreshing);
	indicator.textContent = "Refreshing…";
	indicator.title = refreshing ? (note || "") : "";
}

/*
 * Pulls the current list from the server and redraws it if it has moved. Never clears the rows first: the
 * server answers from the snapshot it already holds, so a poll either brings new rows or says "unchanged"
 * and leaves the list exactly as it is. The scroll position and the selected row survive a redraw, so a
 * background refresh is not felt.
 */
async function refreshChanges(options) {
	const settings = options || {};
	if (state.fetchingChanges || !state.hasProject) {
		return;
	}
	state.fetchingChanges = true;

	const epoch = state.projectEpoch;
	try {
		// Asking for a different number of rows than last time invalidates the version we hold, so leave it
		// off and take the full answer.
		const versionParam = (state.version !== null && !settings.force) ? `&version=${state.version}` : "";
		const response = await fetch(`api/changes?count=${state.requestedCount}${versionParam}`);
		if (!response.ok) {
			throw new Error("api/changes returned " + response.status);
		}
		const body = await response.json();

		// Everything below this point writes to the shared state, and the project may have changed while
		// the request was in flight - which would put the old project's rows, and its snapshot version, into
		// the new project's view. The version is the worse half: the two monitors count independently, so a
		// stale one can match by coincidence and the server will then answer "unchanged" and leave the wrong
		// rows on screen until something moves.
		if (epoch !== state.projectEpoch) {
			return;
		}

		state.exhausted = !body.hasMore;
		setRefreshIndicator(body.refreshing, body.status);

		const problem = document.getElementById("changeerror");
		problem.textContent = [body.error ? "Perforce: " + body.error : "", body.metadataError || ""].filter(Boolean).join(" ");
		problem.classList.toggle("hidden", !problem.textContent);

		if (!body.unchanged) {
			state.version = body.version;
			state.changes = body.changes || [];
			// The sync markers in the icon column and the header both come from api/state; read it in the
			// same breath so it cannot disagree with the rows about to be drawn.
			await loadState().catch(() => { });
			redrawRows();
		}

		// Rows whose Type is still outstanding are on their way; look again shortly rather than waiting out
		// the poll interval, so the column fills in promptly on a cold start.
		if (body.refreshing || body.pendingDetails > 0) {
			scheduleChangePoll(1500);
		} else {
			scheduleChangePoll(CHANGE_POLL_INTERVAL_MS);
		}
	} catch (err) {
		if (epoch !== state.projectEpoch) {
			return;
		}
		// Keep whatever is on screen; the next poll will try again.
		setRefreshIndicator(false, null);
		if (state.changes.length === 0) {
			showError("Failed to load changelists: " + err.message);
		}
		scheduleChangePoll(CHANGE_POLL_INTERVAL_MS);
	} finally {
		// Only the request that still owns the slot may release it: a switch frees it immediately (see
		// resetForProjectSwitch) so the new project can fetch, and a straggler must not clear the flag
		// out from under it.
		if (epoch === state.projectEpoch) {
			state.fetchingChanges = false;
		}
	}
}

// Redraws the list in place, putting the scroll position and the selection back afterwards so a background
// refresh does not move the ground under the user.
function redrawRows() {
	const container = document.getElementById("buildlist");
	const scrollTop = container.scrollTop;
	const selected = state.selectedChange;

	renderRows(state.changes);

	container.scrollTop = scrollTop;
	if (selected !== null) {
		selectRow(selected);
	}
}

function scheduleChangePoll(delay) {
	if (state.changePollTimer !== null) {
		window.clearTimeout(state.changePollTimer);
	}
	state.changePollTimer = window.setTimeout(() => {
		state.changePollTimer = null;
		refreshChanges();
	}, delay);
}

// Asks the server to bring its next Perforce pass forward, then picks the result up. Throttled because
// focus and visibilitychange often arrive together, and alt-tabbing back and forth should not turn into a
// stream of Perforce queries.
let lastForcedRefresh = 0;
const FORCE_REFRESH_THROTTLE_MS = 2000;

async function forceRefresh() {
	const now = Date.now();
	if (now - lastForcedRefresh < FORCE_REFRESH_THROTTLE_MS) {
		return;
	}
	lastForcedRefresh = now;

	try {
		await fetch("api/changes/refresh", { method: "POST" });
	} catch (err) {
		// Poll anyway; the server may still be there.
	}
	await refreshChanges();
}

// Widens the window rather than asking for a page below the last row: 'p4 changes' bounded from above by a
// revision is pathologically slow on a large branch (tens of seconds), while raising -m is not. See
// ChangeMonitor.UpdateChangesAsync.
function loadOlderChanges() {
	if (state.loadingMore || state.exhausted) {
		return;
	}
	state.loadingMore = true;
	state.requestedCount += PAGE_SIZE;
	// The count changed, so the version we hold no longer describes what we are asking for.
	refreshChanges({ force: true }).finally(() => { state.loadingMore = false; });
}

async function load() {
	try {
		await loadState();
	} catch (err) {
		showError("Failed to load workspace data: " + err.message);
	}
	await loadBadgeConfig();
	await refreshChanges();
}

// ---- Projects ---------------------------------------------------------------

async function loadProjects() {
	try {
		const response = await fetch("api/projects");
		if (!response.ok) {
			throw new Error("api/projects returned " + response.status);
		}
		const projects = (await response.json()).projects || [];
		renderProjectTabs(projects);
		state.hasProject = projects.some((x) => x.active);
		return state.hasProject;
	} catch (err) {
		// The strip is navigation, not content: leave whatever is drawn and let the page carry on.
		console.warn("Could not load the project list: " + err.message);
		return state.hasProject;
	}
}

/*
 * What a first run looks like: no project has been initialised, so there is nothing to show and nothing
 * worth polling. Everything the user needs is the + button in the strip above.
 */
function showNoProject() {
	state.hasProject = false;
	if (state.changePollTimer !== null) {
		window.clearTimeout(state.changePollTimer);
		state.changePollTimer = null;
	}

	clearRows();
	const container = document.getElementById("buildlist");
	const message = el("div", "message");
	message.appendChild(document.createTextNode("No project open. Press "));
	message.appendChild(el("strong", null, "+"));
	message.appendChild(document.createTextNode(" above to point UGS at a .uproject in your Perforce workspace."));
	container.appendChild(message);

	setRefreshIndicator(false, null);
	// Dims and disables the header links and the sync options in one go; see the .noproject rules.
	document.body.classList.add("noproject");
	document.getElementById("headerstream").textContent = "(no project)";
	document.getElementById("headerproject").textContent = "\u2014";
	document.getElementById("headerworkspace").textContent = "\u2014";
	document.getElementById("headersynced").textContent = "";
	document.getElementById("headerstatus").textContent = "";
	document.getElementById("syncstatus").textContent = "\u2014";
	document.getElementById("changeerror").classList.add("hidden");
	// Nothing to sync or filter until there is a project.
	document.getElementById("syncbutton").disabled = true;
}

/*
 * Rebuilds the tab strip, keeping the + on the end. The server sends the projects in a stable order, so a
 * tab does not move out from under the pointer when the list is re-read.
 */
function renderProjectTabs(projects) {
	const strip = document.getElementById("streamtabs");
	const addTab = document.getElementById("addprojecttab");
	for (const existing of Array.from(strip.querySelectorAll(".tab:not(.addtab)"))) {
		existing.remove();
	}

	for (const project of projects) {
		const tab = el("div", "tab", project.name);
		tab.title = `${project.clientProject}\n${project.rootDir}`;
		if (project.active) {
			tab.classList.add("active");
		} else {
			tab.addEventListener("click", () => activateProject(project));
		}
		const close = el("button", "close", "×");
		close.type = "button";
		close.title = `Remove ${project.name} from UGS`;
		close.setAttribute("aria-label", close.title);
		close.addEventListener("click", (event) => {
			event.stopPropagation();
			removeProject(project);
		});
		tab.appendChild(close);
		strip.insertBefore(tab, addTab);
	}
}

/*
 * Switches project. Unlike a background refresh this does clear the list: the rows belong to the project
 * being left, and the new project's monitor has its own first pass to make.
 */
async function activateProject(project) {
	const response = await fetch("api/projects/activate", {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ rootDir: project.rootDir, projectPath: project.projectPath })
	});
	const body = await response.json().catch(() => ({}));
	if (!response.ok) {
		showError(body.error || "Could not open that project.");
		return;
	}

	resetForProjectSwitch();
	renderProjectTabs(body.projects || []);
	await load();
}

function resetForProjectSwitch() {
	refreshProjectLogo();
	// Invalidates any request already in flight, and frees the fetch slot so the new project's first
	// refresh is not skipped while the old one is still waiting on the network.
	state.projectEpoch++;
	state.fetchingChanges = false;
	state.hasProject = true;
	document.body.classList.remove("noproject");
	document.getElementById("syncbutton").disabled = false;
	if (state.changePollTimer !== null) {
		window.clearTimeout(state.changePollTimer);
		state.changePollTimer = null;
	}
	state.changes = [];
	state.version = null;
	state.requestedCount = PAGE_SIZE;
	state.exhausted = false;
	state.selectedChange = null;
	state.lastDayKey = null;
	state.currentChangeNumber = -1;
	state.additionalChangeNumbers = new Set();
	state.syncedChangeNumbers = new Set();
	state.stream = null;

	clearRows();
	document.getElementById("buildlist").appendChild(el("div", "message", "Querying Perforce…"));
	// The badge layout is per project, and the old project's error has nothing to say about the new one.
	state.badgeConfig = { badgeGroups: [], serviceBadges: [], descriptionBadges: [] };
	document.getElementById("changeerror").classList.add("hidden");
}

async function removeProject(project) {
	if (!window.confirm(`Remove ${project.name} from UGS?\n\nYour workspace files at ${project.rootDir} will be kept. You can add the project again with +.`)) {
		return;
	}

	const response = await fetch("api/projects/remove", {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ rootDir: project.rootDir, projectPath: project.projectPath })
	});
	const body = await response.json().catch(() => ({}));
	if (response.ok) {
		resetForProjectSwitch();
		renderProjectTabs(body.projects || []);
		if ((body.projects || []).some((entry) => entry.active)) {
			await load();
		} else {
			showNoProject();
		}
	} else {
		showError(body.error || "Could not remove that project.");
	}
}

function openAddProject() {
	document.getElementById("adddialog").classList.remove("hidden");
	document.getElementById("adderror").textContent = "";
	document.getElementById("addoutput").classList.add("hidden");
	document.getElementById("addpath").focus();
}

let browseParent = null;
let browseEpoch = 0;
async function browseProjects(path) {
	const epoch = ++browseEpoch;
	const dialog = document.getElementById("browsedialog");
	const entries = document.getElementById("browseentries");
	const error = document.getElementById("browseerror");
	dialog.classList.remove("hidden");
	error.textContent = "";
	entries.replaceChildren(el("div", "dim", "Loading…"));
	try {
		const response = await fetch("api/projects/browse?path=" + encodeURIComponent(path || "~"));
		const body = await response.json();
		if (epoch !== browseEpoch) return;
		if (!response.ok) throw new Error(body.error || "Could not open that folder.");
		document.getElementById("browsepath").value = body.path;
		browseParent = body.parent;
		document.getElementById("browseup").disabled = !browseParent;
		entries.replaceChildren();
		for (const entry of body.entries) {
			const button = el("button", "browseentry", (entry.isDirectory ? "📁 " : "◇ ") + entry.name);
			button.type = "button";
			button.title = entry.path;
			button.addEventListener("click", () => {
				if (entry.isDirectory) {
					browseProjects(entry.path);
				} else {
					document.getElementById("addpath").value = entry.path;
					document.getElementById("addproject").value = "";
					closeProjectBrowser();
					document.getElementById("addok").focus();
				}
			});
			entries.appendChild(button);
		}
		if (!body.entries.length) entries.appendChild(el("div", "dim", "No folders or .uproject files here."));
	} catch (err) {
		if (epoch !== browseEpoch) return;
		entries.replaceChildren();
		error.textContent = err.message;
	}
}

function closeProjectBrowser() {
	browseEpoch++;
	document.getElementById("browsedialog").classList.add("hidden");
	document.getElementById("addbrowse").focus();
}

function closeAddProject() {
	document.getElementById("adddialog").classList.add("hidden");
}

async function submitAddProject() {
	const error = document.getElementById("adderror");
	const output = document.getElementById("addoutput");
	const button = document.getElementById("addok");

	// 'ugs init' talks to Perforce and can take a few seconds, so say so rather than looking wedged.
	error.textContent = "";
	button.disabled = true;
	button.textContent = "Adding…";
	try {
		const response = await fetch("api/projects/add", {
			method: "POST",
			headers: { "Content-Type": "application/json" },
			body: JSON.stringify({
				path: document.getElementById("addpath").value,
				project: document.getElementById("addproject").value
			})
		});
		const body = await response.json().catch(() => ({}));

		// 'ugs init' failing on a single line means the output and the error message are the same text, so
		// only show the transcript when it has more to say than the message below it.
		const transcript = (body.output || "").trim();
		const shown = transcript.length > 0 && transcript !== (body.error || "").trim();
		output.textContent = shown ? transcript : "";
		output.classList.toggle("hidden", !shown);

		if (!response.ok) {
			error.textContent = body.error || ("api/projects/add returned " + response.status);
			return;
		}

		closeAddProject();
		document.getElementById("addpath").value = "";
		document.getElementById("addproject").value = "";
		resetForProjectSwitch();
		renderProjectTabs(body.projects || []);
		await load();
	} finally {
		button.disabled = false;
		button.textContent = "Add";
	}
}

// ---- Sync -------------------------------------------------------------------

async function startSync(change, only) {
	const what = only
		? `Sync ONLY change ${change}?`
		: (change ? `Sync this workspace to change ${change}?` : "Sync this workspace to latest?");
	if (!window.confirm(what + "\n\nThis modifies files on disk and can transfer a lot of data.")) {
		return;
	}

	const response = await fetch("api/sync", {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: JSON.stringify({
			change: change || 0,
			only: !!only,
			clobber: false,
			build: document.getElementById("optbuild").checked,
			projectFiles: document.getElementById("optgpf").checked,
			fastSync: document.getElementById("optfastsync").checked
		})
	});

	const body = await response.json();
	if (!response.ok) {
		document.getElementById("log").textContent = "Could not start sync: " + (body.error || response.status);
		return;
	}
	document.getElementById("log").textContent = "";
	resetJobCounter();
	pollJob();
}

// p4 prints one line per file through the sync workers, eg "2:p4> Deleted d:/.../Foo.uasset".
// There is no total in stdout, so report a running count rather than a fake percentage.
const FILE_OP_PATTERN = /p4>\s+(Deleted|Updated|Added|Refreshed|Replaced|Reverted)\b/;
// "summary> 1,234 files synced (1,200 downloaded, 2.1 GB; 34 deleted) in 0m 42s." - the summary's last line, logged by
// SyncCommand after the update finishes or fails. Older CLIs don't write it; for those, fall back to their "files synced" line.
const SUMMARY_LINE_PATTERN = /summary>\s+(.+)$/;
const SUMMARY_PATTERN = /([\d,]+) files synced \(([^)]+)\)/;
// "progress> Syncing files... (1,234/5,678) [22%]" - logged by SyncCommand.ReportProgressAsync.
const PROGRESS_PATTERN = /progress>\s+(.*?)\s*\(([\d,]+)\/([\d,]+)\)/;

const jobCounter = { files: 0, approximate: false, lastLine: null, summary: null, summaryFromCli: false, stage: null, done: 0, total: 0 };

function resetJobCounter() {
	jobCounter.files = 0;
	jobCounter.approximate = false;
	jobCounter.lastLine = null;
	jobCounter.summary = null;
	jobCounter.summaryFromCli = false;
	jobCounter.stage = null;
	jobCounter.done = 0;
	jobCounter.total = 0;
}

function summariseJob(lines) {
	if (lines.length === 0) {
		return jobCounter;
	}

	// Find where the previously seen tail sits in this batch, and only count past it.
	let startIndex = 0;
	if (jobCounter.lastLine !== null) {
		const seen = lines.lastIndexOf(jobCounter.lastLine);
		if (seen >= 0) {
			startIndex = seen + 1;
		} else {
			// The buffer rolled over further than one poll: lines were dropped before we saw them.
			jobCounter.approximate = true;
		}
	}

	for (let i = startIndex; i < lines.length; i++) {
		if (FILE_OP_PATTERN.test(lines[i])) {
			jobCounter.files++;
		}
		// The summary> line wins over the older line, which newer CLIs still write (in a form that matches it) just above
		const summaryLine = SUMMARY_LINE_PATTERN.exec(lines[i]);
		if (summaryLine) {
			jobCounter.summary = summaryLine[1];
			jobCounter.summaryFromCli = true;
		} else if (!jobCounter.summaryFromCli) {
			const match = SUMMARY_PATTERN.exec(lines[i]);
			if (match) {
				jobCounter.summary = match[0];
			}
		}
	}
	// A real fraction beats a bare count; take the newest progress line in this batch.
	for (let i = lines.length - 1; i >= 0; i--) {
		const match = PROGRESS_PATTERN.exec(lines[i]);
		if (match) {
			jobCounter.stage = match[1];
			jobCounter.done = Number(match[2].replace(/,/g, ""));
			jobCounter.total = Number(match[3].replace(/,/g, ""));
			break;
		}
	}

	jobCounter.lastLine = lines[lines.length - 1];
	return jobCounter;
}

async function pollJob() {
	try {
		const response = await fetch("api/job");
		const job = await response.json();

		const log = document.getElementById("log");
		if (job.lines && job.lines.length > 0) {
			const atBottom = log.scrollTop + log.clientHeight >= log.scrollHeight - 20;
			log.textContent = job.lines.join("\n");
			if (atBottom) {
				log.scrollTop = log.scrollHeight;
			}
		}

		const stats = summariseJob(job.lines || []);
		if (typeof job.fileCount === "number") {
			// The server counts as lines arrive, so it stays exact once the log buffer rolls over.
			stats.files = job.fileCount;
			stats.approximate = false;
		}
		document.getElementById("jobdescription").textContent = job.running ? job.description + "…" : (job.result || job.description);
		// hasProject too: pollJob runs on its own timer, and would otherwise re-enable the button a second
		// after the empty state disabled it.
		document.getElementById("syncbutton").disabled = job.running || !state.hasProject;

		// Header status, mirroring the WinForms "Syncing to changelist N... | Hide Log | Cancel" line.
		const syncLine = document.getElementById("syncline");
		const progressLine = document.getElementById("syncprogressline");
		if (job.running) {
			syncLine.classList.remove("hidden");
			progressLine.classList.remove("hidden");
			document.getElementById("synctarget").textContent = job.change > 0
				? `Syncing to changelist ${job.change}…`
				: job.description + "…";
			const fill = document.querySelector(".progressfill");
			let label;
			if (stats.total > 0) {
				const percent = Math.min(100, (stats.done / stats.total) * 100);
				label = `${stats.stage || "Syncing files…"} (${stats.done.toLocaleString()}/${stats.total.toLocaleString()})`;
				// Determinate: width tracks the fraction, so drop the indeterminate animation.
				fill.classList.add("determinate");
				fill.style.width = percent.toFixed(1) + "%";
				document.getElementById("syncprogresstext").textContent = `${label} — ${percent.toFixed(0)}%`;
			} else if (/^Sync/i.test(job.description || "")) {
				const prefix = stats.approximate ? "~" : "";
				label = `Syncing files… (${prefix}${stats.files.toLocaleString()} so far)`;
				fill.classList.remove("determinate");
				fill.style.width = "";
				document.getElementById("syncprogresstext").textContent = label;
			} else {
				// Not a sync, so there are no file operations to count: name the job instead of claiming to
				// be syncing files, and leave the bar indeterminate.
				label = job.description + "…";
				fill.classList.remove("determinate");
				fill.style.width = "";
				document.getElementById("syncprogresstext").textContent = label;
			}
			markSyncingRow(job.change, label);
		} else {
			syncLine.classList.add("hidden");
			progressLine.classList.add("hidden");
			markSyncingRow(null, null);
			if (stats.summary) {
				document.getElementById("syncstatus").textContent = stats.summary;
			}
		}

		if (job.running) {
			state.jobPollTimer = window.setTimeout(pollJob, 1000);
		} else if (state.jobPollTimer !== null) {
			state.jobPollTimer = null;
			// Sync finished: pick up the new synced changelist and user badges. Forced, because the workspace
			// has moved and the monitor's next scheduled pass could be most of a minute away.
			lastForcedRefresh = 0;
			forceRefresh();
		}
	} catch (err) {
		document.getElementById("jobdescription").textContent = "Lost contact with the server: " + err.message;
	}
}

// ---- Sync filter ------------------------------------------------------------

let filterScope = "workspace";   // matches the active tab: "workspace" or "global"
let filterData = null;
let filterRequestEpoch = 0;

// Pending edits, committed as one 'ugs filter' call when Save is pressed - the WinForms dialog's OK.
let pending = { include: new Set(), exclude: new Set(), general: {}, view: null };

function resetPending() {
	pending = { include: new Set(), exclude: new Set(), general: {}, view: null };
}

function pendingCount() {
	return pending.include.size + pending.exclude.size +
		Object.keys(pending.general).length + (pending.view === null ? 0 : 1);
}

function updateDirtyIndicator() {
	const count = pendingCount();
	const note = document.getElementById("filterdirty");
	note.textContent = count === 0 ? "" : `${count} unsaved change${count === 1 ? "" : "s"}`;
	document.getElementById("filterapply").disabled = count === 0;
}

async function openFilter() {
	discardFilterEdits();
	document.getElementById("filterdialog").classList.remove("hidden");
	await refreshFilter();
}

async function refreshFilter() {
	const epoch = ++filterRequestEpoch;
	const container = document.getElementById("filtercategories");
	container.textContent = "Loading…";
	try {
		const response = await fetch("api/filter");
		if (!response.ok) {
			throw new Error(`HTTP ${response.status}`);
		}
		const data = await response.json();
		if (epoch !== filterRequestEpoch) { return; }
		filterData = data;
		renderFilter();
	} catch (err) {
		if (epoch !== filterRequestEpoch) { return; }
		container.textContent = "Failed to read filter: " + err.message;
	}
}

function scopeSettings() {
	if (!filterData) {
		return {};
	}
	return (filterScope === "global" ? filterData.global : filterData.workspace) || {};
}

// Effective state of a category, taking any pending edit into account.
function categoryChecked(category) {
	if (pending.include.has(category.id)) {
		return true;
	}
	if (pending.exclude.has(category.id)) {
		return false;
	}
	return category.enabled;
}

function onCategoryToggled(category, checked) {
	pending.include.delete(category.id);
	pending.exclude.delete(category.id);
	// Only record a change if it differs from what is already saved.
	if (checked !== category.enabled) {
		(checked ? pending.include : pending.exclude).add(category.id);
	}
	updateDirtyIndicator();
}

function renderFilter() {
	if (!filterData) {
		return;
	}

	const settings = scopeSettings();
	for (const input of document.querySelectorAll("[data-general]")) {
		const key = input.dataset.general;
		const value = key in pending.general ? pending.general[key] : settings[key];
		input.checked = value === true;
		input.indeterminate = value === null || value === undefined;
		input.disabled = key === "syncBaseContent" && filterScope === "global";
	}

	document.getElementById("presetvalue").textContent = "(none reported)";

	const container = document.getElementById("filtercategories");
	container.textContent = "";
	// The WinForms dialog lists categories alphabetically rather than in config order.
	const sorted = (filterData.categories || []).slice().sort((a, b) => a.name.localeCompare(b.name));
	for (const category of sorted) {
		const label = el("label");
		const checkbox = el("input");
		checkbox.type = "checkbox";
		checkbox.checked = categoryChecked(category);
		checkbox.addEventListener("change", () => onCategoryToggled(category, checkbox.checked));
		label.appendChild(checkbox);
		label.appendChild(el("span", null, category.name));
		if (category.scope) {
			label.appendChild(el("span", "scope", "(" + category.scope + ")"));
		}
		container.appendChild(label);
	}

	// Do not stomp on text the user is editing.
	if (pending.view === null) {
		document.getElementById("viewtext").value = (settings.view || []).join("\n");
	}

	const combined = filterData.combinedView || [];
	document.getElementById("combinedviewnote").textContent = combined.length > 0
		? `Combined view currently resolves to ${combined.length} line(s) across global, workspace and category filters.`
		: "";

	updateDirtyIndicator();
}

async function saveFilter(closeAfter) {
	const status = document.getElementById("filterdirty");
	if (pendingCount() === 0) {
		if (closeAfter) {
			hideFilter();
		}
		return;
	}
	status.textContent = "Saving…";
	status.className = "dim";

	const body = {
		include: Array.from(pending.include),
		exclude: Array.from(pending.exclude),
		allProjects: "allProjects" in pending.general ? pending.general.allProjects : null,
		localProjects: "localProjects" in pending.general ? pending.general.localProjects : null,
		allProjectsInSln: "allProjectsInSln" in pending.general ? pending.general.allProjectsInSln : null,
		uprojectSpecificSln: "uprojectSpecificSln" in pending.general ? pending.general.uprojectSpecificSln : null,
		syncBaseContent: "syncBaseContent" in pending.general ? pending.general.syncBaseContent : null,
		view: pending.view === null ? null : pending.view.split("\n"),
		global: filterScope === "global"
	};

	try {
		const response = await fetch("api/filter/apply", {
			method: "POST",
			headers: { "Content-Type": "application/json" },
			body: JSON.stringify(body)
		});
		const result = await response.json();
		if (response.ok && result.exitCode === 0) {
			resetPending();
			if (closeAfter) {
				hideFilter();
				return;
			}
			await refreshFilter();
			status.textContent = "Saved";
			status.className = "ok";
			window.setTimeout(() => { if (status.textContent === "Saved") { status.textContent = ""; } }, 2500);
		} else {
			status.textContent = "Save failed: " + (result.output || response.status);
			status.className = "error";
		}
	} catch (err) {
		status.textContent = "Save failed: " + err.message;
		status.className = "error";
	}
}

function hideFilter() {
	document.getElementById("filterdialog").classList.add("hidden");
}

// Cancel discards pending edits; anything already applied stays applied.
function cancelFilter() {
	filterRequestEpoch++;
	discardFilterEdits();
	hideFilter();
}

function discardFilterEdits() {
	resetPending();
	// Restore the controls immediately, including when the next server read is slow or fails.
	document.getElementById("viewtext").value = (scopeSettings().view || []).join("\n");
	renderFilter();
	updateDirtyIndicator();
}

// ---- Resizable columns ------------------------------------------------------

// Defaults are the widths from WorkspaceControl.Designer.cs.
const COLUMNS = [
	{ key: "icon", width: 45 },
	{ key: "type", width: 100 },
	{ key: "change", width: 74 },
	{ key: "time", width: 60 },
	{ key: "author", width: 120 },
	{ key: "description", width: 245 },
	{ key: "robomerge", width: 120 },
	{ key: "cis", width: 184 },
	{ key: "status", width: 375, shrink: true }
];

const COLUMN_STORAGE_KEY = "ugs.columnWidths";

function loadColumnWidths() {
	try {
		const saved = JSON.parse(window.localStorage.getItem(COLUMN_STORAGE_KEY) || "{}");
		for (const column of COLUMNS) {
			const width = Number(saved[column.key]);
			if (Number.isFinite(width) && width >= 16) {
				column.width = width;
			}
		}
	} catch (err) {
		// Corrupt or unavailable storage just means default widths.
	}
}

function saveColumnWidths() {
	try {
		const saved = {};
		for (const column of COLUMNS) {
			saved[column.key] = column.width;
		}
		window.localStorage.setItem(COLUMN_STORAGE_KEY, JSON.stringify(saved));
	} catch (err) {
		// Non-fatal; widths just will not persist.
	}
}

function applyColumnWidths() {
	// Every column is a plain length so it can be dragged to any width. A trailing minmax(0, 1fr) filler
	// soaks up leftover space and collapses to zero when there is none, so no column imposes a minimum
	// that would push the grid wider than the window and produce a horizontal scrollbar.
	// Status is minmax(0, width): it takes its set width when there is room and shrinks instead of pushing
	// the grid wider than the window, since its text is the least interesting thing to scroll to.
	const template = COLUMNS
		.map((column) => (column.shrink ? `minmax(0, ${column.width}px)` : `${column.width}px`))
		.join(" ") + " minmax(0, 1fr)";
	document.getElementById("buildlist").style.gridTemplateColumns = template;
}

function initColumnResizers() {
	const headerCells = document.querySelectorAll("#buildlist .row.header .cell");
	headerCells.forEach((cellNode, index) => {
		if (index >= COLUMNS.length) {
			return;
		}
		const resizer = el("span", "resizer");
		resizer.addEventListener("mousedown", (event) => beginResize(event, index, resizer));
		resizer.addEventListener("dblclick", () => {
			COLUMNS[index].width = COLUMNS[index].key === "description" ? 245 : COLUMNS[index].width;
			applyColumnWidths();
			saveColumnWidths();
		});
		cellNode.appendChild(resizer);
	});
}

function beginResize(event, index, resizer) {
	event.preventDefault();
	const startX = event.clientX;
	const startWidth = COLUMNS[index].width;
	resizer.classList.add("dragging");
	document.body.classList.add("resizing");

	function onMove(moveEvent) {
		const width = Math.max(16, startWidth + (moveEvent.clientX - startX));
		COLUMNS[index].width = width;
		applyColumnWidths();
	}

	function onUp() {
		resizer.classList.remove("dragging");
		document.body.classList.remove("resizing");
		window.removeEventListener("mousemove", onMove);
		window.removeEventListener("mouseup", onUp);
		saveColumnWidths();
	}

	window.addEventListener("mousemove", onMove);
	window.addEventListener("mouseup", onUp);
}

// ---- Wiring -----------------------------------------------------------------

document.getElementById("contextmenu").addEventListener("click", async (event) => {
	const item = event.target.closest(".menuitem");
	if (!item || item.classList.contains("disabled")) {
		return;
	}
	hideContextMenu();

	const change = state.selectedChange;
	switch (item.dataset.action) {
		case "sync":
			await startSync(change, false);
			break;
		case "synconly":
			await startSync(change, true);
			break;
		case "copy":
			await navigator.clipboard.writeText(String(change));
			break;
		case "badges": {
			const row = state.changes.find((x) => x.number === change);
			const badge = (row && row.badges || []).find((x) => x.url);
			if (badge) {
				window.open(badge.url, "_blank");
			}
			break;
		}
	}
});

document.addEventListener("click", (event) => {
	if (!event.target.closest("#contextmenu")) {
		hideContextMenu();
	}
});
document.addEventListener("keydown", (event) => {
	if (event.key === "Escape") {
		hideContextMenu();
		if (!document.getElementById("filterdialog").classList.contains("hidden")) {
			cancelFilter();
		}
	}
});

document.getElementById("syncbutton").addEventListener("click", () => startSync(state.selectedChange, false));
document.getElementById("syncnowlink").addEventListener("click", (e) => { e.preventDefault(); startSync(state.selectedChange, false); });
document.getElementById("filterlink").addEventListener("click", (e) => { e.preventDefault(); openFilter(); });
document.getElementById("filterok").addEventListener("click", () => saveFilter(true));
document.getElementById("filterapply").addEventListener("click", () => saveFilter(false));
document.getElementById("filtercancel").addEventListener("click", cancelFilter);

for (const tab of document.querySelectorAll(".dialogbody .tab")) {
	tab.addEventListener("click", () => {
		if (pendingCount() > 0 && !window.confirm("Switching scope discards unsaved changes. Continue?")) {
			return;
		}
		resetPending();
		filterScope = tab.dataset.scope;
		for (const other of document.querySelectorAll(".dialogbody .tab")) {
			other.classList.toggle("active", other === tab);
		}
		renderFilter();
	});
}

for (const input of document.querySelectorAll("[data-general]")) {
	input.addEventListener("change", () => {
		pending.general[input.dataset.general] = input.checked;
		updateDirtyIndicator();
	});
}

const viewText = document.getElementById("viewtext");
viewText.addEventListener("input", () => {
	pending.view = viewText.value;
	updateDirtyIndicator();
});
document.getElementById("viewcopy").addEventListener("click", () => navigator.clipboard.writeText(viewText.value));
document.getElementById("viewpaste").addEventListener("click", async () => {
	viewText.value = await navigator.clipboard.readText();
	pending.view = viewText.value;
	updateDirtyIndicator();
});
document.getElementById("viewclear").addEventListener("click", () => {
	viewText.value = "";
	pending.view = "";
	updateDirtyIndicator();
});
document.getElementById("hidelog").addEventListener("click", (event) => {
	event.preventDefault();
	const panel = document.querySelector(".logpanel");
	const hidden = panel.classList.toggle("hidden");
	document.getElementById("hidelog").textContent = hidden ? "Show Log" : "Hide Log";
});
document.getElementById("synccancel").addEventListener("click", async (event) => {
	event.preventDefault();
	await fetch("api/job/cancel", { method: "POST" });
	pollJob();
});

async function launchTool(tool) {
	const response = await fetch("api/launch", {
		method: "POST",
		headers: { "Content-Type": "application/json" },
		body: JSON.stringify({ tool: tool })
	});
	if (!response.ok) {
		const body = await response.json().catch(() => ({}));
		document.getElementById("jobdescription").textContent = body.error || `Could not launch ${tool}`;
	}
}

/*
 * Downloads Submit Tool and registers it as a P4V custom tool. The package is ~36MB, so this takes a few
 * seconds; the output goes to the log panel because that is where a tool's output belongs, and the link
 * reports progress in the meantime.
 */
async function installSubmitTool() {
	const link = document.getElementById("toolsubmittool");
	const original = link.textContent;
	const log = document.getElementById("log");

	link.textContent = "Installing SubmitTool\u2026";
	link.classList.add("busylink");
	log.textContent = "Installing Submit Tool\u2026\n";
	try {
		const response = await fetch("api/tools/submittool", { method: "POST" });
		const body = await response.json().catch(() => ({}));

		log.textContent = (body.log || "").trim() || "No output.";
		if (!response.ok) {
			log.textContent += "\n\nFailed: " + (body.error || response.status);
			document.getElementById("jobdescription").textContent = "Could not install Submit Tool";
			return;
		}

		document.getElementById("jobdescription").textContent = "Submit Tool installed";
		// Picks the label up as "Update SubmitTool".
		await loadState().catch(() => { });
	} catch (err) {
		log.textContent += "\nFailed: " + err.message;
	} finally {
		link.classList.remove("busylink");
		// loadState rewrites the label when it succeeds; put the old one back if it did not run.
		if (link.textContent.startsWith("Installing")) {
			link.textContent = original;
		}
	}
}

async function generateProjectFiles() {
	const response = await fetch("api/generate", { method: "POST" });
	const body = await response.json().catch(() => ({}));
	if (!response.ok) {
		document.getElementById("jobdescription").textContent = body.error || "Could not generate project files";
		return;
	}
	document.getElementById("log").textContent = "";
	resetJobCounter();
	pollJob();
}

/*
 * Opens ZenDashboard. When it has not been built yet the server starts a UAT build as a job instead and
 * opens the dashboard when that succeeds, so follow it in the log panel like a sync.
 */
async function launchZenDashboard() {
	const response = await fetch("api/tools/zendashboard", { method: "POST" });
	const body = await response.json().catch(() => ({}));
	if (!response.ok) {
		document.getElementById("jobdescription").textContent = body.error || "Could not launch ZenDashboard";
		return;
	}
	if (body.building) {
		document.getElementById("log").textContent = "";
		resetJobCounter();
		pollJob();
	} else {
		document.getElementById("jobdescription").textContent = "ZenDashboard launched.";
	}
}

document.getElementById("toolzen").addEventListener("click", (e) => { e.preventDefault(); launchZenDashboard(); });
document.getElementById("toolvscode").addEventListener("click", (e) => { e.preventDefault(); launchTool("vscode"); });
document.getElementById("toolushell").addEventListener("click", (e) => { e.preventDefault(); launchTool("ushell"); });
document.getElementById("tooluba").addEventListener("click", (e) => { e.preventDefault(); launchTool("uba"); });
document.getElementById("toolp4v").addEventListener("click", (e) => { e.preventDefault(); launchTool("p4v"); });
document.getElementById("toolfiles").addEventListener("click", (e) => { e.preventDefault(); launchTool("files"); });
document.getElementById("toolgenerate").addEventListener("click", (e) => { e.preventDefault(); generateProjectFiles(); });
document.getElementById("toolsubmittool").addEventListener("click", (e) => { e.preventDefault(); installSubmitTool(); });
document.getElementById("toolhorde").addEventListener("click", (e) => {
	e.preventDefault();
	if (state.hordeUrl) {
		window.open(state.hordeUrl, "_blank");
	}
});

// Attach handlers before starting the request; a local 404 can finish before this script loads.
// Keep missing artwork hidden, and refresh it when the active project changes.
const projectLogo = document.getElementById("projectlogo");
projectLogo.addEventListener("load", () => projectLogo.classList.remove("hidden"));
projectLogo.addEventListener("error", () => projectLogo.classList.add("hidden"));
function refreshProjectLogo() {
	projectLogo.classList.add("hidden");
	projectLogo.src = "api/logo?project=" + Date.now();
}
refreshProjectLogo();

const darkModeCheckbox = document.getElementById("darkmode");
darkModeCheckbox.addEventListener("change", (event) => {
	document.documentElement.classList.toggle("dark", event.target.checked);
});

// ?theme=dark selects the dark palette up front, which also makes the view scriptable for screenshots.
if (new URLSearchParams(window.location.search).get("theme") === "dark") {
	darkModeCheckbox.checked = true;
	document.documentElement.classList.add("dark");
}

document.getElementById("buildlist").addEventListener("scroll", (event) => {
	const list = event.target;
	if (list.scrollTop + list.clientHeight >= list.scrollHeight - 200) {
		loadOlderChanges();
	}
});

/*
 * Refresh when the window comes back to the front. Both events are wired because they answer different
 * questions: visibilitychange covers the tab or app window being shown again (and the browser throttles
 * timers while it is hidden, so the list can be well out of date by then), while focus covers coming back to
 * an already-visible window from another application.
 */
document.addEventListener("visibilitychange", () => {
	if (document.visibilityState === "visible") {
		forceRefresh();
	}
});
window.addEventListener("focus", () => forceRefresh());

document.getElementById("refreshbutton").addEventListener("click", () => forceRefresh());

document.getElementById("addprojecttab").addEventListener("click", () => openAddProject());
document.getElementById("addcancel").addEventListener("click", () => closeAddProject());
document.getElementById("addok").addEventListener("click", () => submitAddProject());
document.getElementById("addbrowse").addEventListener("click", () => browseProjects(document.getElementById("addpath").value));
document.getElementById("browseup").addEventListener("click", () => browseProjects(browseParent));
document.getElementById("browsehome").addEventListener("click", () => browseProjects("~"));
document.getElementById("browsego").addEventListener("click", () => browseProjects(document.getElementById("browsepath").value));
document.getElementById("browsecancel").addEventListener("click", closeProjectBrowser);
document.getElementById("browsedialog").addEventListener("keydown", (event) => {
	if (event.key === "Escape") { event.preventDefault(); closeProjectBrowser(); }
});
document.getElementById("browsepath").addEventListener("keydown", (event) => {
	if (event.key === "Enter") { event.preventDefault(); browseProjects(event.target.value); }
});
// Enter submits from either field, since the dialog is two text boxes and a button.
for (const id of ["addpath", "addproject"]) {
	document.getElementById(id).addEventListener("keydown", (event) => {
		if (event.key === "Enter") {
			event.preventDefault();
			submitAddProject();
		} else if (event.key === "Escape") {
			closeAddProject();
		}
	});
}

loadColumnWidths();
applyColumnWidths();
initColumnResizers();
// The project list decides whether there is anything to load: on a first run there is not, and asking for
// state or changes would only produce errors to show the user.
loadProjects().then((hasProject) => hasProject ? load() : showNoProject());
pollJob();

// ?filter=1 opens the Sync Filter straight away, which also makes it scriptable for screenshots.
if (new URLSearchParams(window.location.search).has("filter")) {
	openFilter();
}
