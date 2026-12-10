// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { action, makeObservable, observable } from "mobx";
import { observer } from "mobx-react-lite";
import { useEffect } from "react";
import { TestOutcome } from "./api";
import { firstFailurePhase } from "./failureChips";
import { demotedLast, groupByKey, withoutKey } from "./listUtils";
import { outcomeRank } from "./resultFreshness";
import { teamRecency } from "./teamRecents";
import { computeTrend, matchTestIssues, orderTeams, poolIssueMatches, rankPlatforms, sumPhases, teamHealthStars } from "./teamStats";
import { latestResultsOf } from "./testAutomationSummary";
import { TestTeamDetailsModal } from "./testAutomationTeam";
import { TeamHealthWidget, TeamSummaryWidget } from "./testAutomationTeamWidgets";
import type { MetadataRef, TestDataHandler, TestNameRef, TestSessionResult } from "./testData";
import { TestCadence, healthFromStars, healthStars } from "./testHealthData";
import type { TestHealthItem } from "./testHealthData";
import { testIssueHandler } from "./testIssue";
import { TestTeamItem, testTeamHandler } from "./testTeam";
import type { TestTeamProxy } from "./testTeam";

const TEAM_KEY = "team";
const PLATFORM_KEY = "Platform";

// a wrapping Fluent Stack with a gap is wider than its parent and adds a horizontal scrollbar
const stripStyle: React.CSSProperties = { display: "flex", flexWrap: "wrap", gap: 8, paddingBottom: 8 };

// The team opened from a widget. The dialog is hosted once, outside the strips: saving a team reloads the lists,
// which unmounts the strips, and the dialog has to outlive that.
class TeamDialogStore {
    constructor() {
        makeObservable(this);
    }

    @observable.ref
    item?: TestTeamItem = undefined;

    @action
    open(team: TestTeamProxy, handler: TestDataHandler) {
        this.item = new TestTeamItem(team, handler);
    }

    @action
    close() {
        this.item = undefined;
    }
}

const teamDialogStore = new TeamDialogStore();

// mount once, somewhere that stays mounted while the hub reloads
export const TeamDetailsDialogHost: React.FC = observer(() => {
    useEffect(() => () => teamDialogStore.close(), []);
    const item = teamDialogStore.item;
    return item ? <TestTeamDetailsModal item={item} onDismiss={() => teamDialogStore.close()} /> : null;
});

// inStream: the team has results in the stream, whatever the other filters
type StripTeam = { team: TestTeamProxy, inStream: boolean };

// The registered teams of the team filter. Teams without results in the stream come last, as in the sidebar.
const selectedRegisteredTeams = (handler: TestDataHandler): StripTeam[] => {
    const teams = new Map<string, TestTeamProxy>();
    (handler.filterState.testmeta?.get(TEAM_KEY) ?? []).forEach(text => {
        const team = testTeamHandler.resolve(text);
        if (team?.id && !teams.has(team.id)) {
            teams.set(team.id, team);
        }
    });
    // no team in the filter is the common case, skip the walk over the stream tests
    if (teams.size === 0) {
        return [];
    }
    const noResult = handler.streamTeamsWithoutResults;
    const withResults = new Set<string>();
    handler.getAllStreamTestMetaValues(TEAM_KEY).forEach(text => {
        const id = testTeamHandler.resolve(text)?.id;
        if (id && !noResult.has(text.toLowerCase())) {
            withResults.add(id);
        }
    });
    const ordered = orderTeams<TestTeamProxy>(Array.from(teams.values()), teamRecency).map(team => ({ team, inStream: withResults.has(team.id!) }));
    return demotedLast(ordered, t => !t.inStream);
};

const teamIdOf = (test: TestNameRef) => testTeamHandler.resolve(test.team)?.id;

// the latest result of a test in one environment
type LatestResult = { test: TestNameRef, platform?: string, session: TestSessionResult };

const fingerprintsOf = (results: LatestResult[]) => results.flatMap(r => Array.from(r.session.errorFingerprints?.keys() ?? []));

// Each test against the issues linked to it, as the test rows do. Matching the whole team against one pool of issues
// would let an issue of one test cover the fingerprint of another.
const issueMatchesByTest = (results: LatestResult[]) => new Map(Array.from(groupByKey(results, r => r.test.id), ([testId, testResults]) =>
    [testId, matchTestIssues(fingerprintsOf(testResults), testIssueHandler.getAllIssuesByTestId(testId).filter(issue => !!issue))]));

const NO_FINGERPRINT: ReadonlySet<string> = new Set();

export const TeamSummaryStrip: React.FC<{ handler: TestDataHandler }> = observer(({ handler }) => {
    handler.subscribeToFilter();
    handler.subscribeToSearch();
    testTeamHandler.subscribeToIndexUpdate();
    testIssueHandler.subscribeToIndexUpdate();

    const teams = selectedRegisteredTeams(handler);
    const status = handler.selectedStatusStream;
    const streamRef = handler.stream ? handler.testStreams.get(handler.stream) : undefined;
    if (!teams.length || !status || !streamRef) {
        return null;
    }

    const selectedTags = handler.selectedTags;
    const collect = (tests: Iterable<TestNameRef>, metas: MetadataRef[]): LatestResult[] => {
        const results: LatestResult[] = [];
        for (const test of tests) {
            latestResultsOf(status.tests.get(test), metas, selectedTags).forEach(([meta, metaStatus]) =>
                results.push({ test, platform: meta.getValue(PLATFORM_KEY), session: metaStatus.getLastSession()! }));
        }
        return results;
    };

    const state = handler.filterState;
    const filtered = collect(handler.filteredTests, handler.filteredMetadata);
    // the platform chips ignore the Platform filter, so a filtered out platform stays listed
    let pool = filtered;
    if (state.metadata?.has(PLATFORM_KEY)) {
        const metas = streamRef.getMatchingMeta(withoutKey(state.metadata, PLATFORM_KEY));
        const tests = status.getMatchingTests(streamRef.getMatchingTests(state.tests, state.tags, state.testmeta), metas);
        pool = collect(tests, Array.from(metas));
    }

    const filteredByTeam = groupByKey(filtered, r => teamIdOf(r.test));
    const poolByTeam = pool === filtered ? filteredByTeam : groupByKey(pool, r => teamIdOf(r.test));
    const activePlatforms = new Set(state.metadata?.get(PLATFORM_KEY) ?? []);
    const commitTime = (session: TestSessionResult) => {
        const time = (handler.commitIdDates.get(session.commitId) ?? session.start)?.getTime();
        return time > 0 ? time : undefined;
    };

    return <div style={stripStyle}>
        {teams.map(({ team, inStream }) => {
            const results = filteredByTeam.get(team.id!) ?? [];
            const poolResults = poolByTeam.get(team.id!) ?? [];
            const { succeeded, failed, catastrophic } = sumPhases(results.map(r => r.session));
            const matches = issueMatchesByTest(results);
            const poolMatches = pool === filtered ? matches : issueMatchesByTest(poolResults);
            const platforms = rankPlatforms(poolResults.map(({ test, platform, session }) => {
                const unknown = poolMatches.get(test.id)?.unknown ?? NO_FINGERPRINT;
                const link = firstFailurePhase(session.errorFingerprints, unknown, session.phasesFailedCount + session.phasesUnspecifiedCount);
                const rank = outcomeRank(session.outcome);
                return { platform, session, cue: link.target, knownOnly: link.knownOnly, time: commitTime(session), outcomeRank: rank };
            }));
            return <TeamSummaryWidget key={team.id} name={team.name} color={team.color} hasResults={inStream && results.length > 0}
                issues={poolIssueMatches(matches.values())} succeeded={succeeded} failed={failed} catastrophic={catastrophic}
                platforms={platforms} activePlatforms={activePlatforms}
                onOpen={() => teamDialogStore.open(team, handler)}
                onTogglePlatform={p => activePlatforms.has(p) ? handler.removeMetadata(PLATFORM_KEY, p) : handler.addMetadata(PLATFORM_KEY, p)} />;
        })}
    </div>;
});

export const TeamHealthStrip: React.FC<{ handler: TestDataHandler, items: TestHealthItem[] }> = observer(({ handler, items }) => {
    handler.subscribeToFilter();
    handler.subscribeToSearch();
    testTeamHandler.subscribeToIndexUpdate();

    const teams = handler.stream ? selectedRegisteredTeams(handler) : [];
    if (!teams.length) {
        return null;
    }

    const status = handler.getStatusStream(handler.stream!);
    const itemsByTeam = groupByKey(items, i => teamIdOf(i.nameRef));
    // too few runs to compare, or to cap the team's grade
    const hasTooFewRuns = (item: TestHealthItem) => item.cadence === TestCadence.Limited || item.cadence === TestCadence.NotRun;
    const historiesOf = (item: TestHealthItem) => item.metaRefs.map(meta =>
        (status?.tests.get(item.nameRef)?.sessions.get(meta)?.history ?? []).filter(s => s.outcome !== TestOutcome.Skipped));

    return <div style={stripStyle}>
        {teams.map(({ team, inStream }) => {
            const teamItems = itemsByTeam.get(team.id!) ?? [];
            const stars = teamHealthStars(teamItems.map(i => ({ stars: healthStars.get(i.health) ?? 0, caps: !hasTooFewRuns(i) })));
            const tests = teamItems.map(i => ({
                name: i.displayMeta ? `${i.nameRef.name} - ${i.displayMeta}` : i.nameRef.name,
                health: i.health,
                failureRate: i.healthExplain?.failureRate
            }));
            const trend = computeTrend(teamItems.map(i => ({ excluded: hasTooFewRuns(i), histories: historiesOf(i) })));
            return <TeamHealthWidget key={team.id} name={team.name} color={team.color} hasResults={inStream && teamItems.length > 0}
                health={stars === undefined ? undefined : healthFromStars(stars)} tests={tests} trend={trend}
                onOpen={() => teamDialogStore.open(team, handler)} />;
        })}
    </div>;
});
