// Copyright Epic Games, Inc. All Rights Reserved.

// Admin tweakables panel. Renders the live-tweakable settings and the recent
// stomp backout-restore decision log, and applies changes via the admin API.
//
// All dynamic values are written with jQuery .text() / value setters and never
// interpolated into HTML, so a value coming back from the server cannot inject
// markup.

function showAdminMessage(text, isError) {
	const $msg = $('#adminMessage').empty();
	$('<div>')
		.addClass(isError ? 'alert alert-danger' : 'alert alert-success')
		.attr('role', 'alert')
		.text(text)
		.appendTo($msg);
}

// Build the per-row editor control for a tweakable, seeded with its current
// effective value. Returns a function that reads the control's current value.
function buildEditor(t) {
	let $input;
	let $control;
	let readValue;

	if (t.type === 'bool') {
		// Slider switch matching the dark-mode toggle (track + sliding thumb +
		// On/Off label). role="switch" keeps it keyboard-accessible; the on/off
		// state is driven by aria-checked rather than the global theme class.
		const checked = !!t.effectiveValue;
		const $btn = $('<button type="button" class="tweak-switch" role="switch">')
			.attr('aria-checked', checked ? 'true' : 'false')
			.attr('aria-label', t.label);
		$btn.append(
			$('<span class="tweak-switch-track" aria-hidden="true">')
				.append($('<span class="tweak-switch-thumb">')),
			// Label mirrors the Deployed column, which renders booleans as true/false.
			$('<span class="tweak-switch-label">').text(checked ? 'true' : 'false')
		);
		$btn.on('click', () => {
			const now = $btn.attr('aria-checked') !== 'true';
			$btn.attr('aria-checked', now ? 'true' : 'false');
			$('.tweak-switch-label', $btn).text(now ? 'true' : 'false');
		});
		$input = $btn;
		$control = $btn;
		readValue = () => $btn.attr('aria-checked') === 'true' ? 'true' : 'false';
	}
	else if (t.type === 'enum') {
		$input = $('<select class="form-control form-control-sm">');
		(t.enumValues || []).forEach(v => {
			$('<option>').attr('value', v).text(v).appendTo($input);
		});
		$input.val(t.effectiveValue);
		$control = $input;
		readValue = () => $input.val();
	}
	else if (t.type === 'string') {
		$input = $('<input type="text" class="form-control form-control-sm">')
			.val(t.effectiveValue);
		$control = $input;
		readValue = () => $input.val();
	}
	else { // int
		$input = $('<input type="number" class="form-control form-control-sm">')
			.val(t.effectiveValue);
		if (t.min !== undefined && t.min !== null) $input.attr('min', t.min);
		if (t.max !== undefined && t.max !== null) $input.attr('max', t.max);
		$control = $input;
		readValue = () => $input.val();
	}

	return { $input, $control, readValue };
}

function renderTweakable(t) {
	const $row = $('<tr>');

	const $setting = $('<td>');
	$('<strong>').text(t.label).appendTo($setting);
	$('<div>').addClass('text-muted').css('font-size', '0.85em').text(t.description).appendTo($setting);
	$setting.appendTo($row);

	const editor = buildEditor(t);
	const $valueCell = $('<td>');
	editor.$control.appendTo($valueCell);
	if (t.overridden) {
		$('<span>')
			.addClass('badge badge-warning')
			.css('margin-left', '0.5em')
			.text('overridden')
			.appendTo($valueCell);
	}
	$valueCell.appendTo($row);

	$('<td>').text(String(t.bootValue)).appendTo($row);

	// envVar is empty for runtime-only levers (e.g. log verbosity).
	$('<td>').append($('<code>').text(t.envVar || '(runtime only)')).appendTo($row);

	const $applyCell = $('<td>');
	$('<button>')
		.addClass('btn btn-sm btn-primary')
		.text('Apply')
		.click(() => applyTweakable(t.key, editor.readValue()))
		.appendTo($applyCell);
	$applyCell.appendTo($row);

	return $row;
}

function renderTweakables(list) {
	const $body = $('#tweakablesBody').empty();
	(list || []).forEach(t => $body.append(renderTweakable(t)));
}

function loadTweakables() {
	$.get('/api/admin/tweakables')
		.done(data => renderTweakables(data))
		.fail(xhr => showAdminMessage('Failed to load tweakables: ' + (xhr.responseText || xhr.statusText), true));
}

function applyTweakable(key, value) {
	$.post('/api/admin/tweakables/' + encodeURIComponent(key) + '?value=' + encodeURIComponent(value))
		.done(data => {
			showAdminMessage('Applied "' + key + '". Remember: this resets on restart.', false);
			// The handler returns the fresh view; re-render from it.
			if (data && data.data) {
				renderTweakables(data.data);
			}
			else {
				loadTweakables();
			}
		})
		.fail(xhr => showAdminMessage('Could not apply "' + key + '": ' + (xhr.responseText || xhr.statusText), true));
}

function backoutClCell(cl, swarmURL) {
	const $td = $('<td>');
	if (!cl) {
		return $td;
	}
	$td.append($(makeClMenuButton(cl, swarmURL)));
	return $td;
}

function renderBackoutLog(list) {
	const $body = $('#backoutLogBody').empty();
	if (!list || list.length === 0) {
		$('<tr>').append($('<td colspan="7">').addClass('text-muted').text('No decisions recorded since startup.')).appendTo($body);
		return;
	}
	list.forEach(e => {
		const $row = $('<tr>');
		$('<td>').text(new Date(e.time).toLocaleString()).appendTo($row);
		$('<td>').text(e.target).appendTo($row);
		backoutClCell(e.sourceCl, e.swarmURL).appendTo($row);
		backoutClCell(e.newCl, e.swarmURL).appendTo($row);
		$('<td>').text(e.outcome).appendTo($row);
		$('<td>').text(e.fileCount).appendTo($row);
		$('<td>').text(e.detail || '').appendTo($row);
		$body.append($row);
	});
}

function loadBackoutLog() {
	$.get('/api/admin/backout-restore-log')
		.done(data => renderBackoutLog(data))
		.fail(xhr => showAdminMessage('Failed to load backout-restore log: ' + (xhr.responseText || xhr.statusText), true));
}

function renderCollisionLog(list) {
	const $body = $('#collisionLogBody').empty();
	if (!list || list.length === 0) {
		$('<tr>').append($('<td colspan="7">').addClass('text-muted').text('No collisions swallowed since startup.')).appendTo($body);
		return;
	}
	list.forEach(e => {
		const $row = $('<tr>');
		$('<td>').text(new Date(e.time).toLocaleString()).appendTo($row);
		$('<td>').text(e.edge).appendTo($row);
		backoutClCell(e.sourceCl, e.swarmURL).appendTo($row);
		backoutClCell(e.collidingCl, e.swarmURL).appendTo($row);
		$('<td>').text(e.fileCount).appendTo($row);
		$('<td>').text(e.outcome).appendTo($row);
		$('<td>').text(e.detail || '').appendTo($row);
		$body.append($row);
	});
}

function loadCollisionLog() {
	$.get('/api/admin/integration-collision-log')
		.done(data => renderCollisionLog(data))
		.fail(xhr => showAdminMessage('Failed to load integration-collision log: ' + (xhr.responseText || xhr.statusText), true));
}

function formatMs(ms) {
	if (ms < 1000) return ms + ' ms';
	const seconds = ms / 1000;
	if (seconds < 60) return seconds.toFixed(1) + ' s';
	const minutes = seconds / 60;
	if (minutes < 60) return minutes.toFixed(1) + ' min';
	return (minutes / 60).toFixed(1) + ' h';
}

// One caller's counts per operation or per p4 command, most p4 time first
function callerBreakdown(title, entries, withRequests) {
	const $table = $('<table class="table table-sm">').css('margin-bottom', '0.5em');
	const $head = $('<tr>').append($('<th>').text(title));
	if (withRequests) {
		$head.append($('<th>').text('Requests'), $('<th>').text('Request time'), $('<th>').text('Request failures'));
	}
	$head.append($('<th>').text('p4 commands'), $('<th>').text('p4 time'), $('<th>').text('p4 failures'));
	$('<thead>').append($head).appendTo($table);
	const $body = $('<tbody>').appendTo($table);
	Object.keys(entries || {})
		.sort((a, b) => entries[b].p4Ms - entries[a].p4Ms || entries[b].requests - entries[a].requests)
		.forEach(name => {
			const c = entries[name];
			const $row = $('<tr>').append($('<td>').text(name));
			if (withRequests) {
				$row.append($('<td>').text(c.requests), $('<td>').text(formatMs(c.requestMs)), $('<td>').text(c.requestFailures));
			}
			$row.append($('<td>').text(c.p4Commands), $('<td>').text(formatMs(c.p4Ms)), $('<td>').text(c.p4Failures));
			$body.append($row);
		});
	return $table;
}

// Signed-in users' web reads that ran no p4 commands (mostly dashboard polling) are counted together as user '*'
const isSharedWebRow = r => r.channel === 'web' && r.user === '*';

// Caller table columns. share is of all p4 time in the window, not just the rows the filter shows.
const CALLER_COLUMNS = [
	{ key: 'channel', label: 'Channel', text: true, value: r => r.channel },
	{ key: 'user', label: 'User', text: true, value: r => r.user,
		show: (v, r) => isSharedWebRow(r) ? '(all users, dashboard refresh)' : !v && r.channel === 'web' ? '(not signed in)' : v },
	{ key: 'agent', label: 'Agent', text: true, value: r => r.agent },
	{ key: 'requests', label: 'Requests', value: r => r.totals.requests },
	{ key: 'requestMs', label: 'Request time', value: r => r.totals.requestMs, show: formatMs },
	{ key: 'requestFailures', label: 'Request failures', value: r => r.totals.requestFailures },
	{ key: 'p4Commands', label: 'p4 commands', value: r => r.totals.p4Commands },
	{ key: 'p4Ms', label: 'p4 time', value: r => r.totals.p4Ms, show: formatMs },
	{ key: 'share', label: 'Share of p4 time', value: r => r.share, show: v => v === null ? '' : v.toFixed(1) + '%' },
	{ key: 'p4Failures', label: 'p4 failures', value: r => r.totals.p4Failures },
	{ key: 'lastSeen', label: 'Last seen', value: r => r.lastSeen, show: v => v ? new Date(v).toLocaleString() : '' }
];

const callerTable = {
	view: null,
	sortKey: 'p4Ms',
	descending: true,
	expanded: new Set() // rows left open stay open across a refresh or a re-sort
};

const callerRowKey = r => r.channel + '\n' + r.user + '\n' + r.agent;

// Matches anywhere in the value, as if wrapped in *...*: * is any run of characters, ? any one. Case-insensitive.
function wildcardMatcher(pattern) {
	pattern = pattern.trim();
	if (!pattern) return () => true;
	const source = pattern.split('').map(ch =>
		ch === '*' ? '.*' : ch === '?' ? '.' : ch.replace(/[.+^${}()|[\]\\]/g, '\\$&')).join('');
	const re = new RegExp(source, 'i');
	return value => re.test(value);
}

const CALLER_CHANNELS = [
	{ value: 'core', label: 'core' },
	{ value: 'web', label: 'web' },
	{ value: 'api', label: 'api' },
	{ value: 'mcp', label: 'mcp' },
	{ value: 'slack', label: 'slack' }
];

function checkedChannels() {
	return CALLER_CHANNELS.map(c => c.value).filter(v => $('#callerChannels input[value="' + v + '"]').prop('checked'));
}

// Same checkbox dropdown as the log page's level filter
function buildChannelMenu() {
	const $group = $('#callerChannels').empty();
	CALLER_CHANNELS.forEach(c => {
		const $box = $('<input type="checkbox">').attr('value', c.value).prop('checked', true);
		$('<label>').addClass('level-chip').append($box).append(document.createTextNode(' ' + c.label)).appendTo($group);
	});
	const $shortcuts = $('<div>').addClass('level-shortcuts').prependTo($group);
	$('<a href="#">').addClass('level-shortcut').attr('data-channels', CALLER_CHANNELS.map(c => c.value).join(',')).text('All').appendTo($shortcuts);
	$('<a href="#">').addClass('level-shortcut').attr('data-channels', 'api,mcp').text('Agents (api, mcp)').appendTo($shortcuts);
	$('<a href="#">').addClass('level-shortcut').attr('data-channels', 'web,api,mcp,slack').text('All but core').appendTo($shortcuts);
	updateChannelSummary();
}

function updateChannelSummary() {
	const channels = checkedChannels();
	$('#callerChannelSummary').text(channels.length === CALLER_CHANNELS.length ? 'All channels' : channels.join(', '));
}

function renderCallerHead() {
	const $row = $('<tr>');
	CALLER_COLUMNS.forEach(col => {
		const sorted = callerTable.sortKey === col.key;
		const icon = sorted ? (callerTable.descending ? 'fa-sort-down' : 'fa-sort-up') : 'fa-sort';
		$('<th>')
			.css({ cursor: 'pointer', 'white-space': 'nowrap', 'user-select': 'none' })
			.attr('aria-sort', sorted ? (callerTable.descending ? 'descending' : 'ascending') : 'none')
			.text(col.label + ' ')
			.append($('<i>').addClass('fas ' + icon).css('opacity', sorted ? 1 : 0.35))
			.on('click', () => {
				if (callerTable.sortKey === col.key) {
					callerTable.descending = !callerTable.descending;
				}
				else {
					callerTable.sortKey = col.key;
					// names read best A to Z, numbers biggest first
					callerTable.descending = !col.text;
				}
				renderCallerStats();
			})
			.appendTo($row);
	});
	$('#callerStatsHead').empty().append($row);
}

function renderCallerStats() {
	renderCallerHead();
	const view = callerTable.view;
	const $body = $('#callerStatsBody').empty();
	$('#callerSince').text(view && view.since ? 'From ' + new Date(view.since).toLocaleString() : '');
	const all = (view && view.rows) || [];
	const totalP4Ms = all.reduce((sum, r) => sum + r.totals.p4Ms, 0);
	all.forEach(r => r.share = totalP4Ms > 0 ? 100 * r.totals.p4Ms / totalP4Ms : null);

	const channels = new Set(checkedChannels());
	const userMatches = wildcardMatcher($('#callerUserFilter').val() || '');
	const agentMatches = wildcardMatcher($('#callerAgentFilter').val() || '');
	const rows = all.filter(r => channels.has(r.channel) && userMatches(r.user) && agentMatches(r.agent));

	const col = CALLER_COLUMNS.find(c => c.key === callerTable.sortKey);
	const direction = callerTable.descending ? -1 : 1;
	rows.sort((a, b) => {
		const va = col.value(a), vb = col.value(b);
		const order = col.text ? String(va).localeCompare(String(vb)) : (va || 0) - (vb || 0);
		return direction * order || b.totals.p4Ms - a.totals.p4Ms;
	});

	$('#callerShown').text(all.length === 0 ? '' : `Showing ${rows.length} of ${all.length}`);
	if (rows.length === 0) {
		$('<tr>').append($('<td>').attr('colspan', CALLER_COLUMNS.length).addClass('text-muted')
			.text(all.length === 0 ? 'Nothing recorded in this window.' : 'No callers match the filter.')).appendTo($body);
		return;
	}

	rows.forEach(r => {
		const key = callerRowKey(r);
		const $row = $('<tr>').css('cursor', 'pointer');
		// rows that stand for many people rather than one, greyed out so they don't read as a user
		const groupTooltip = isSharedWebRow(r)
			? 'Every signed-in user\'s page loads and dashboard refreshes, counted together rather than per user. ' +
				'Only reads that ran no p4 commands land here. Anything a user does (pause, skip, reconsider, ...) ' +
				'or any read that ran p4 (e.g. Track Change) is counted under that user\'s own row.'
			: r.channel === 'web' && !r.user
				? 'Requests from people who were not signed in, e.g. the branch map preview page. ' +
					'There is no user to put them down to, so they are counted together here, p4 commands included.'
				: null;
		if (groupTooltip) {
			$row.addClass('text-muted').css('font-style', 'italic').attr('title', groupTooltip);
		}
		CALLER_COLUMNS.forEach(c => {
			const v = c.value(r);
			$('<td>').text(c.show ? c.show(v, r) : v).appendTo($row);
		});

		const $cell = $('<td>').attr('colspan', CALLER_COLUMNS.length);
		if (Object.keys(r.ops || {}).length > 0) {
			$cell.append(callerBreakdown('Operation', r.ops, true));
		}
		$cell.append(callerBreakdown('p4 command', r.commands, false));
		const $detail = $('<tr>').append($cell).toggle(callerTable.expanded.has(key));
		$row.on('click', () => {
			$detail.toggle();
			if (callerTable.expanded.has(key)) callerTable.expanded.delete(key);
			else callerTable.expanded.add(key);
		});
		$body.append($row, $detail);
	});

	// Totals for the rows shown
	const sum = field => rows.reduce((total, r) => total + r.totals[field], 0);
	const shownP4Ms = sum('p4Ms');
	const totals = {
		channel: 'Total', user: '', agent: '',
		requests: sum('requests'), requestMs: formatMs(sum('requestMs')), requestFailures: sum('requestFailures'),
		p4Commands: sum('p4Commands'), p4Ms: formatMs(shownP4Ms),
		share: totalP4Ms > 0 ? (100 * shownP4Ms / totalP4Ms).toFixed(1) + '%' : '',
		p4Failures: sum('p4Failures'), lastSeen: ''
	};
	const $total = $('<tr>').css('font-weight', 'bold');
	CALLER_COLUMNS.forEach(c => $('<td>').text(totals[c.key]).appendTo($total));
	$body.append($total);
}

function loadCallerStats() {
	$.get('/api/admin/caller-stats?window=' + encodeURIComponent($('#callerWindow').val()))
		.done(data => {
			callerTable.view = data;
			renderCallerStats();
		})
		.fail(xhr => showAdminMessage('Failed to load caller activity: ' + (xhr.responseText || xhr.statusText), true));
}

$(function() {
	loadTweakables();
	loadBackoutLog();
	loadCollisionLog();
	// before the first load, which filters on it
	buildChannelMenu();
	loadCallerStats();
	$('#callerWindow').on('change', loadCallerStats);
	$('#callerRefresh').on('click', loadCallerStats);
	$('#callerChannels').on('change', 'input', function () {
		// at least one channel stays on, otherwise there is nothing to show
		if (checkedChannels().length === 0) {
			$(this).prop('checked', true);
			return;
		}
		updateChannelSummary();
		renderCallerStats();
	});
	$('#callerChannels').on('click', '.level-shortcut', function (e) {
		e.preventDefault();
		const wanted = $(this).attr('data-channels').split(',');
		$('#callerChannels input').each(function () { $(this).prop('checked', wanted.includes($(this).val())); });
		updateChannelSummary();
		renderCallerStats();
	});
	$(document).on('click', e => {
		if (!$(e.target).closest('#callerChannelMenu').length) $('#callerChannelMenu').removeAttr('open');
	});
	$(document).on('keydown', e => {
		if (e.key === 'Escape') $('#callerChannelMenu').removeAttr('open');
	});
	$('#callerUserFilter, #callerAgentFilter').on('input', renderCallerStats);
});
