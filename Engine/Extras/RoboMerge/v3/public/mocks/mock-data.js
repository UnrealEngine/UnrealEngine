// Copyright Epic Games, Inc. All Rights Reserved.
// mock-data.js — canned /api/branches payload covering every visual state
// the dashboard renders. Loaded by /mocks/index.html via an AJAX shim, so the
// existing boilerplate.js code path runs unchanged against this fixture.
//
// All identifiers are deliberately generic so the fixture stays usable as
// documentation regardless of product.

(function () {
	const now = Date.now();
	const minutesAgo = m => new Date(now - m * 60_000).toISOString();
	const hoursAgo   = h => new Date(now - h * 60 * 60_000).toISOString();
	const daysAgo    = d => new Date(now - d * 24 * 60 * 60_000).toISOString();

	const SWARM = 'https://swarm.example.com';

	// makeDef builds a BranchDefForStatus. flowsTo entries are upper-cased and
	// matching edgeProperties entries are filled in automatically — the flow-
	// graph code does `new Map(def.edgeProperties).get(target).lastGoodCLPath`
	// and crashes silently when an entry is missing.
	function makeDef(bot, name, opts) {
		opts = opts || {};
		const upper = s => s.toUpperCase();
		const flowsTo = (opts.flowsTo || []).map(upper);
		const gateMap = opts.gates || {};   // { 'TARGET-NAME': 'gate path' }
		const edgeProperties = flowsTo.map(target => {
			const props = {};
			if (gateMap[target]) props.lastGoodCLPath = gateMap[target];
			return [target, props];
		});
		// forceFlowTo / defaultFlow / blockAssetTargets all reference targets
		// that get compared against flowsTo's uppercase entries downstream
		// (flow.graph.js builds Sets keyed by `name + '->' + targetId`, where
		// targetId comes from the uppercase alias). Normalize here so the
		// fixture can use friendly mixed-case without silently falling back
		// to "onRequest" for every edge.
		return {
			name,
			rootPath: opts.rootPath || `//Depot/${bot}/${name}/...`,
			upperName: name.toUpperCase(),
			visibility: 'public',
			isMonitored: opts.isMonitored !== false,
			aliases: [name.toUpperCase(), ...(opts.aliases || [])],
			blockAssetTargets: (opts.blockAssetTargets || []).map(([k, v]) => [upper(k), v]),
			bot,
			config: opts.config || {},
			defaultFlow: (opts.defaultFlow || []).map(upper),
			graphFilteredTargets: [],
			flowsTo,
			forceFlowTo: (opts.forceFlowTo || []).map(upper),
			edgeProperties
		};
	}

	// Edge objects are keyed in the branch's `edges` map by UPPERCASE target
	// name, matching how stomp.js / skip.js look them up.
	function makeEdge(bot, sourceName, targetName, fields) {
		return Object.assign({
			name: `${sourceName}->${targetName}`,
			target: targetName,
			targetStream: `//Depot/${bot}/${targetName}`,
			rootPath: `//Depot/${bot}/${targetName}/...`,
			display_name: targetName,
			last_cl: 51_360_000 + Math.floor(Math.random() * 50_000),
			swarmURL: SWARM,
			is_active: false,
			is_available: true,
			is_blocked: false,
			is_paused: false,
			resolver: 'robomerge',
			disallowSkip: false,
			incognitoMode: false,
			excludeAuthors: [],
			excludeDescriptions: [],
			serverID: 'main',
			num_changes_remaining: 0
		}, fields || {});
	}

	// ------------------------------------------------------------------
	// TEST — the everyday-states bot
	//   Topology:
	//     Main ──┬─→ Dev-Staging ─→ Dev ─┬─→ Dev-Beta-Staging ─→ Dev-Beta
	//            │                       └─→ Partner-Staging  ─→ Partner
	//            └─→ Dev-Beta
	//     Release (standalone)
	// ------------------------------------------------------------------
	const testBranches = [
		// 1. Plain running branch with two healthy edges. Dev-Staging is
		//    force-flowed (auto-merge / solid arrow), Dev-Beta is only listed
		//    in defaultFlow (blue solid "Default flow" arrow).
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Main', {
				flowsTo: ['Dev-Staging', 'Dev-Beta'],
				forceFlowTo: ['Dev-Staging'],
				defaultFlow: ['Dev-Beta']
			}),
			display_name: 'Main',
			last_cl: 51_360_138,
			swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			queue: [], conflicts: [], tick_count: 1234,
			edges: {
				'DEV-STAGING': makeEdge('TEST', 'Main', 'Dev-Staging', { last_cl: 51_790_039 }),
				'DEV-BETA':    makeEdge('TEST', 'Main', 'Dev-Beta',    { last_cl: 51_790_120 })
			}
		},

		// 2. Active (currently processing a CL) — forced flow into Dev.
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Dev-Staging', {
				flowsTo: ['Dev'],
				forceFlowTo: ['Dev']
			}),
			display_name: 'Dev-Staging',
			last_cl: 51_790_039,
			swarmURL: SWARM,
			is_active: true, is_available: true, is_blocked: false, is_paused: false,
			status_msg: 'Integrating CL 51790041 → Dev',
			status_since: minutesAgo(2),
			queue: [], conflicts: [], tick_count: 998,
			edges: {
				'DEV': makeEdge('TEST', 'Dev-Staging', 'Dev', {
					is_active: true,
					status_msg: 'Resolving',
					status_since: minutesAgo(2)
				})
			}
		},

		// 3. Manually paused branch. Partner-Staging is on-request (gray
		//    dashed); Dev-Beta-Staging is a block-assets target (dashed +
		//    open diamond head) — exercises that legend row.
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Dev', {
				flowsTo: ['Dev-Beta-Staging', 'Partner-Staging'],
				blockAssetTargets: [['Dev-Beta-Staging', 'all']]
			}),
			display_name: 'Dev',
			last_cl: 52_654_663,
			swarmURL: SWARM,
			is_active: false, is_available: false, is_blocked: false, is_paused: true,
			manual_pause: {
				type: 'manual-lock',
				owner: 'user.one',
				message: 'Paused while we investigate a CIS regression — do not resume until coord with the build channel.',
				startedAt: hoursAgo(3)
			},
			queue: [], conflicts: [], tick_count: 700,
			edges: {
				'DEV-BETA-STAGING': makeEdge('TEST', 'Dev', 'Dev-Beta-Staging'),
				'PARTNER-STAGING':  makeEdge('TEST', 'Dev', 'Partner-Staging')
			}
		},

		// 4. Blocked by merge conflict, NOT yet acknowledged
		// (linked from /mocks/skip.html and /mocks/stomp.html)
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Dev-Beta-Staging', { flowsTo: ['Dev-Beta'] }),
			display_name: 'Dev-Beta-Staging',
			last_cl: 53_193_321,
			swarmURL: SWARM,
			is_active: false, is_available: false, is_blocked: true, is_paused: false,
			blockage: {
				type: 'branch-stop',
				owner: 'user.two',
				author: 'user.two',
				message: 'Merge conflict on Source/Module/Sample.cpp',
				change: 53_193_322,
				targetBranchName: 'Dev-Beta',
				kind: 'Merge conflict',
				startedAt: minutesAgo(25)
			},
			lastBlockage: 53_193_322,
			queue: [],
			conflicts: [{
				cl: 53_193_322,
				sourceCl: 53_193_322,
				target: 'Dev-Beta',
				kind: 'Merge conflict',
				author: 'user.two',
				owner: 'user.two',
				slackLinks: ['https://example.slack.com/archives/C123/p1700000000000000']
			}],
			tick_count: 500,
			edges: {
				'DEV-BETA': makeEdge('TEST', 'Dev-Beta-Staging', 'Dev-Beta', {
					is_blocked: true,
					is_available: false,
					last_cl: 53_193_300,
					blockage: {
						type: 'branch-stop', owner: 'user.two', author: 'user.two',
						message: 'Merge conflict on Source/Module/Sample.cpp',
						change: 53_193_322, targetBranchName: 'Dev-Beta',
						kind: 'Merge conflict', startedAt: minutesAgo(25)
					}
				})
			}
		},

		// 5. Blocked by merge conflict, ACKNOWLEDGED
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Partner-Staging', { flowsTo: ['Partner'] }),
			display_name: 'Partner-Staging',
			last_cl: 53_730_052,
			swarmURL: SWARM,
			is_active: false, is_available: false, is_blocked: true, is_paused: false,
			blockage: {
				type: 'branch-stop',
				owner: 'user.three', author: 'user.three',
				message: 'Files locked by partner workspace',
				change: 53_730_055,
				targetBranchName: 'Partner',
				kind: 'Exclusive check-out',
				startedAt: hoursAgo(4),
				acknowledger: 'user.four',
				acknowledgedAt: hoursAgo(3)
			},
			lastBlockage: 53_730_055,
			queue: [],
			conflicts: [{
				cl: 53_730_055, sourceCl: 53_730_055, target: 'Partner',
				kind: 'Exclusive check-out', author: 'user.three', owner: 'user.three',
				slackLinks: []
			}],
			tick_count: 410,
			edges: {
				'PARTNER': makeEdge('TEST', 'Partner-Staging', 'Partner', {
					is_blocked: true, is_available: false,
					last_cl: 53_730_040,
					blockage: {
						type: 'branch-stop', owner: 'user.three', author: 'user.three',
						message: 'Files locked by partner workspace',
						change: 53_730_055, targetBranchName: 'Partner',
						kind: 'Exclusive check-out', startedAt: hoursAgo(4),
						acknowledger: 'user.four', acknowledgedAt: hoursAgo(3)
					}
				})
			}
		},

		// 6. Blocked by syntax error (no targetBranchName, no edges affected)
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Release', { flowsTo: [] }),
			display_name: 'Release',
			last_cl: 52_603_957,
			swarmURL: SWARM,
			is_active: false, is_available: false, is_blocked: true, is_paused: false,
			blockage: {
				type: 'branch-stop',
				owner: 'user.five', author: 'user.five',
				message: '#robomerge tag pointed at a non-existent stream "Dev-Bogus"',
				change: 52_603_958,
				kind: 'Syntax error',
				startedAt: daysAgo(1)
			},
			lastBlockage: 52_603_958,
			queue: [],
			conflicts: [{
				cl: 52_603_958, sourceCl: 52_603_958,
				kind: 'Syntax error', author: 'user.five', owner: 'user.five',
				slackLinks: []
			}],
			tick_count: 380,
			edges: {}
		},

		// Leaf branches — referenced as flowsTo targets above. Without their
		// own def entries the flow-graph builder hits an undefined node and
		// throws on `++dstInfo.importance`.
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			def: makeDef('TEST', 'Dev-Beta', { flowsTo: [] }),
			display_name: 'Dev-Beta', last_cl: 53_193_300, swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			queue: [], conflicts: [], tick_count: 220, edges: {}
		},
		{
			bot: 'TEST',
			branch_spec_cl: 51_700_000,
			// graphNodeColor exercises the dark-mode swap: in light mode the
			// node fills yellow; in dark mode the color survives as the
			// border + label tint on a uniform dark surface.
			def: makeDef('TEST', 'Partner', {
				flowsTo: [],
				config: { graphNodeColor: 'yellow' }
			}),
			display_name: 'Partner', last_cl: 53_730_040, swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			queue: [], conflicts: [], tick_count: 180, edges: {}
		}
	];

	// ------------------------------------------------------------------
	// TEST2 — gate / queue / deferred / retrying / windowBypass
	// ------------------------------------------------------------------
	const test2Branches = [
		// 7. Deferred (forced flow into Dev-A)
		{
			bot: 'TEST2',
			branch_spec_cl: 51_900_000,
			def: makeDef('TEST2', 'Main', {
				flowsTo: ['Dev-A'],
				forceFlowTo: ['Dev-A']
			}),
			display_name: 'Main',
			last_cl: 51_360_147,
			swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			deferred_cl: 51_360_200,
			queue: [], conflicts: [], tick_count: 222,
			edges: {
				'DEV-A': makeEdge('TEST2', 'Main', 'Dev-A', { deferred_cl: 51_360_200 })
			}
		},

		// 8. Retrying after a transient failure (forced flow into Dev-B)
		{
			bot: 'TEST2',
			branch_spec_cl: 51_900_000,
			def: makeDef('TEST2', 'Dev-A', {
				flowsTo: ['Dev-B'],
				forceFlowTo: ['Dev-B']
			}),
			display_name: 'Dev-A',
			last_cl: 51_854_919,
			swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			retry_cl: 51_854_920,
			lastBlockage: 51_854_920,
			queue: [], conflicts: [], tick_count: 188,
			edges: {
				'DEV-B': makeEdge('TEST2', 'Dev-A', 'Dev-B', { retry_cl: 51_854_920, lastBlockage: 51_854_920 })
			}
		},

		// 9. Reconsider queue + windowBypass
		{
			bot: 'TEST2',
			branch_spec_cl: 51_900_000,
			def: makeDef('TEST2', 'Dev-B', { flowsTo: [] }),
			display_name: 'Dev-B',
			last_cl: 52_603_924,
			swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			windowBypass: true,
			queue: [
				{ cl: 53_500_001, who: 'user.six', timestamp: now - 5 * 60_000 },
				{ cl: 53_500_002, who: 'user.six', timestamp: now - 4 * 60_000 }
			],
			conflicts: [], tick_count: 95,
			edges: {}
		},

		// 10. Gated branch — edge holds at a gate file and is waiting on CIS
		//     for the next CL to be marked good. Exercises gateClosedMessage,
		//     waitingForCISLink, and the green "last good CL" pill.
		{
			bot: 'TEST2',
			branch_spec_cl: 51_900_000,
			// forceFlowTo + a gate path on the same target → the edge
			// renders as the orange "Gated auto merge" style.
			def: makeDef('TEST2', 'Gated-Branch', {
				flowsTo: ['Gated-Target'],
				forceFlowTo: ['Gated-Target'],
				gates: { 'GATED-TARGET': '//Depot/Test2/gates/gated-target.json' }
			}),
			display_name: 'Gated-Branch',
			last_cl: 53_446_028,
			swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			queue: [], conflicts: [], tick_count: 60,
			edges: {
				'GATED-TARGET': makeEdge('TEST2', 'Gated-Branch', 'Gated-Target', {
					num_changes_remaining: 12,
					num_changes_remaining_bound: 'lower',
					waitingForCISLink: 'https://ci.example.com/job/12345',
					// gateClosedMessage is what surfaces the "waiting on CIS" line
					// in the status cell — without it the message stays hidden.
					gateClosedMessage: 'Waiting on green CIS for CL 53446028',
					status_msg: 'Waiting on green CIS for CL 53446028',
					status_since: minutesAgo(45),
					lastGoodCL: 53_446_022,
					lastGoodCLPath: '//Depot/Test2/gates/gated-target.json',
					lastGoodCLDate: hoursAgo(2),
					lastGoodCLJobLink: 'https://ci.example.com/job/12340'
				})
			}
		},

		// Leaf branch — Gated-Target is referenced by Gated-Branch's flowsTo.
		{
			bot: 'TEST2',
			branch_spec_cl: 51_900_000,
			def: makeDef('TEST2', 'Gated-Target', {
				flowsTo: [],
				config: { graphNodeColor: 'lightblue' }
			}),
			display_name: 'Gated-Target', last_cl: 53_446_022, swarmURL: SWARM,
			is_active: false, is_available: true, is_blocked: false, is_paused: false,
			queue: [], conflicts: [], tick_count: 50, edges: {}
		}
	];

	// ------------------------------------------------------------------
	// TEST3 — dead bot (showing crash recovery UI)
	// ------------------------------------------------------------------
	const test3Branches = []; // none — bot crashed

	const branches = [...testBranches, ...test2Branches, ...test3Branches];

	window.__mockBranchData = {
		started: hoursAgo(72),
		version: 'mock-v0.0.0 (cl mock)',
		user: {
			userName: 'mock.user',
			displayName: 'mock.user (mock)',
			privileges: ['fte', 'admin']
		},
		branches,
		botStates: [
			['TEST',  { isRunningBots: true,  lastBranchspecCl: 51_700_000, aliases: ['T1'] }],
			['TEST2', { isRunningBots: true,  lastBranchspecCl: 51_900_000, aliases: ['T2'] }],
			['TEST3', { isRunningBots: false, lastError: {
				nodeBot: 'TEST3',
				error: 'Bot crashed during graph compilation:\n  TypeError: Cannot read property "edges" of undefined\n  at NodeBot.tick (src/robo/nodebot.ts:512:18)'
			}}]
		]
	};
})();
