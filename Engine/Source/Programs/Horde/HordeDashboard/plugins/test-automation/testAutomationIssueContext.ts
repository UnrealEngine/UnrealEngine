// Copyright Epic Games, Inc. All Rights Reserved.

import { mergeStyleSets } from "@fluentui/react";
import { action, makeObservable, observable } from "mobx";
import { defaultQueryWeeks, MetadataRef, TestDataHandler, TestMetaStatus, TestPhaseRef, TestPhaseStatus, TestSessionResult } from "./testData";
import { MapSet, TestIssue, TestIssueProxy, TestIssueType, TestPhaseOutcomeChain, TestPhaseOutcomeEntry, isTestIssueProxy, testIssueHandler } from "./testIssue";
import dashboard from "horde/backend/Dashboard";
import { DomainNameColors, TestPhaseOutcomeResult } from "./testAutomationCommon";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { TestPhaseOutcome } from "./api";
import { projectStore } from "horde/backend/ProjectStore";
import { EventLevel } from "./testEventsModel";
import { PollBase } from "horde/backend/PollBase";
import { getHordeTheme } from "horde/styles/theme";
import { getHordeStyling } from "horde/styles/Styles";
import { ISSUE_PARAM, ISSUES_PARAM, focusSeedIds, isFocusedMeta, metaLabelOf, savedFilterValues, TrackerFocus } from "./testAutomationTracker";
import { planPinSync } from "./issuePins";

export const issueListHeaderHeight = 42;
const maxNumberOfErrorEvents = 5;
const maxSizeOfErrorEvent = 300;
export const maxDays = defaultQueryWeeks * 7;
// pulse cadence, matching Build Health's step outcome table
export const testIssueRefreshTime = 120000;

export const sectionTitleBackground = () => dashboard.darktheme? "#67676722" : "#8f8f8f68";
export const sectionTitleEdge = () => dashboard.darktheme ? getHordeStyling().modeColors.background + "cb" : "#c4c3c3cb";

export const issueStyles = {
    linkTag: {
        backgroundColor: dashboard.darktheme ? "#ffffff0f" : "#0000000f",
        borderLeft: `3px solid ${dashboard.darktheme ? "#ffffff3f" : "#0000003f"}`,
        padding: '2px 7px',
        borderRadius: 3,
        selectors: {
            '&.highlighted' : {
                backgroundColor : dashboard.darktheme ? "#ffffff31" : "#00000031"
            }
        }
    },
    linkTagSmall: {
        borderLeft: `3px solid ${dashboard.darktheme ? "#ffffff3f" : "#0000003f"}`,
        backgroundColor: dashboard.darktheme ? "#ffffff0f" : "#0000000f",
        padding: '2px 5px',
        borderRadius: 3,
        selectors: {
            '.text' : {
                display: 'inline-block',
                maxWidth: 90,
                overflow: 'hidden' as const,
                textOverflow: 'ellipsis',
                whiteSpace: 'nowrap',
                verticalAlign: 'bottom'
            },
            '&:hover .text' : { maxWidth: 'none' }
        }
    },
    linkTagSmallBottom: {
        borderBottom: `3px solid ${dashboard.darktheme ? "#ffffff3f" : "#00000062"}`,
        backgroundColor: dashboard.darktheme ? "#ffffff0f" : "#0000000f",
        padding: '2px 5px',
        borderRadius: 3
    },
    metaTag: {
        backgroundColor: dashboard.darktheme ? "#00000048" : "#ffffff68",
        padding: '4px 8px',
        borderRadius: 10
    },
    mergeTag: {
        border: `1px solid ${dashboard.darktheme ? "#ffffff3f" : "#0000003f"}`,
        backgroundColor: dashboard.darktheme ? "#00000048" : "#ffffff48",
        padding: '2px 5px',
        borderRadius: 5
    },
    phaseTag: {
        backgroundColor: "#67676748",
        padding: '3px 5px',
        borderRadius: 5
    },
    selectGutter: {
        paddingLeft: 2,
        borderRadius: '4px 0px 0px 4px',
        borderLeft: `8px solid ${dashboard.darktheme ? '#ffffff44' : '#0000004c'}`
    }
}

let _customClasses: any;
export const getCustomClasses = () => {

   const theme = getHordeTheme();
   const { modeColors } = getHordeStyling();

   const background = dashboard.darktheme ? modeColors.background : "#FAF9F9";

   const customClasses = _customClasses ?? mergeStyleSets({
      actionBar: {
         backgroundColor: background,
         fontSize: "12px !important",
         ':hover': {
            filter: dashboard.darktheme ? undefined : "brightness(95%)",
         },
         selectors: {
            '.ms-Button': {
               minWidth: 64,
               height: 32
            },
            '.ms-Icon': {
               fontSize: "12px !important"
            },
            '.ms-Button:hover': {
               backgroundColor: dashboard.darktheme ? theme.palette.neutralLight : undefined
            },
            '.ms-CommandBar': {
               backgroundColor: background
            },
            '.ms-Button--commandBar': {
               backgroundColor: background
            },
            'a&.ms-Button': {
               color: theme.palette.neutralPrimary
            },
            'a&.ms-Button:hover': {
               color: theme.palette.neutralDark
            },
         }
      },
      actionBarAlt: {
         backgroundColor: background,
         fontSize: "12px !important",
         ':hover': {
            filter: dashboard.darktheme ? undefined : "brightness(95%)",
         },
         selectors: {
            '.ms-Button': {
               minWidth: 64,
               height: 32
            },
            '.ms-Icon': {
               fontSize: "12px !important"
            },
            '.ms-Button:hover': {
               backgroundColor: dashboard.darktheme ? theme.palette.neutralLight : undefined
            },
            '.ms-CommandBar': {
               backgroundColor: background
            },
            '.ms-Button--commandBar': {
               backgroundColor: dashboard.darktheme ? theme.palette.neutralLighter : theme.palette.neutralQuaternaryAlt
            },
         }
      },
      container: {
         selectors: {
            '.ms-List-cell:nth-child(even)': {
               background: "rgb(230, 229, 229)",
            },
            '.ms-List-cell:nth-child(odd)': {
               background: "#FFFFFF",
            }
         }
      }

   });

   _customClasses = customClasses;
   return customClasses;
}

const maxSummaryAttempts = 3;

// single registry driving filter state, matching and UI; add new filters here only
export type IssueFilterDef = {
    id: string;
    label: string;
    kind: 'multiselect' | 'text';
    getValues: (issue: TestIssueType, ctx: TestIssueContext) => string[];
    // values come from fetched outcomes, so the filter is skipped until they're in
    needsOutcomes?: boolean;
    // value listed first in suggestions
    pinnedValue?: (ctx: TestIssueContext) => string | undefined;
    // allValues lets a def disambiguate clashes (same stream name in two projects)
    displayValue?: (value: string, allValues: string[]) => string;
    // option tooltip, defaults to the display value
    tooltipValue?: (value: string) => string | undefined;
};

export const issueFilterDefs: IssueFilterDef[] = [
    { id: 'status', label: 'Status', kind: 'multiselect', getValues: (issue) => [issue.status] },
    { id: 'summary', label: 'Summary', kind: 'text', getValues: (issue, ctx) => ctx.getIssueSummaryTexts(issue) },
    {
        id: 'platform', label: 'Platforms', kind: 'multiselect', needsOutcomes: true,
        getValues: (issue, ctx) => ctx.getIssueMetadata(issue).map(m => m.getValue('Platform')).filter((p): p is string => !!p)
    },
    { id: 'metadata', label: 'Envs', kind: 'multiselect', needsOutcomes: true, getValues: (issue, ctx) => ctx.getIssueMetadata(issue).map(m => metaLabelOf(m.getValues())) },
    {
        id: 'stream', label: 'Streams', kind: 'multiselect', needsOutcomes: true, pinnedValue: (ctx) => ctx.stream,
        getValues: (issue, ctx) => ctx.getIssueStreamIds(issue),
        displayValue: (id, allIds) => {
            const name = projectStore.streamById(id)?.name ?? id;
            const clashes = allIds.some(other => other !== id && (projectStore.streamById(other)?.name ?? other) === name);
            if (!clashes) return name;
            const projectName = projectStore.streamById(id)?.project?.name;
            return projectName ? `${projectName} - ${name}` : name;
        },
        tooltipValue: (id) => {
            const stream = projectStore.streamById(id);
            const name = stream?.name ?? id;
            return stream?.project?.name ? `${stream.project.name} - ${name}` : name;
        }
    },
];

export class TestIssueContext extends PollBase {
    constructor(handler: TestDataHandler, status: TestMetaStatus) {
        super(testIssueRefreshTime);
        this._dataHandler = handler;
        this.testStatus = status;
        this._unAcknowlegeIssues = [];
        this._cached_summary = new Map();
        this._projectStreamColors = new DomainNameColors();
        const saved = userStorage.getItem(StoreKey.IssueFilterState);
        this._filterValues = new Map(Array.from(saved?.values ?? [], ([id, values]) => [id, new Set(values)]));
        this._filterText = new Map(saved?.text ?? []);
        this._showResolved = !!saved?.showResolved;
        makeObservable(this);
        this.init();
    }

    // stop the pulse for good, PollBase.stop only clears the current timer
    dispose() {
        this._disposed = true;
        this._forcedRefresh = false;
        this._queuedRefresh = false;
        this.stop();
    }

    // the only funnel into PollBase's timer, and it re-arms before it ever reaches poll
    async update() {
        if (this._disposed) return;
        return super.update();
    }

    // a manual click refreshes even while paused, staged edits survive it
    requestRefresh() {
        if (this._disposed) return;
        this._forcedRefresh = true;
        this.forceUpdate();
    }

    // invalidate the caches, refetch, then re-read the latest sessions
    async poll(): Promise<void> {
        // consume before any early out, a dropped click must not force a later tick
        const forced = this._forcedRefresh;
        this._forcedRefresh = false;

        // forceUpdate clears PollBase's in flight flag, so guard against interleaving resets
        if (this.refreshing || this._disposed) {
            return;
        }

        if ((this.isRefreshPaused && !forced) || !this.isKnownIssuesLoaded) {
            // owed tick, resumeRefresh runs it as soon as the user is done
            if (this.isRefreshPaused) this._queuedRefresh = true;
            return;
        }

        this._queuedRefresh = false;

        this.setRefreshing(true);
        try {
            // let it finish, bailing mid way would leave the history reset
            await this._dataHandler.refreshTestSessions(this.testStatus.test);
            if (this._disposed) return;
            // phase outcomes only move when the test ran again, and this has to read before init snapshots it
            const phaseIds = this.sessionsKey !== this._sessionsKey? this.phaseIds : undefined;
            await testIssueHandler.refreshTest(this.testStatus.test, phaseIds, this.stream);
            if (this._disposed) return;
            // linked tickets can change status independently of test runs, don't hold the refresh on it
            this.queryExternalIssueStates(true);
            this.retryFailedPrefetch();
            this.init();
            this.setLastRefreshDate();
        } finally {
            this.setRefreshing(false);
        }
    }

    init() {
        this._latestSessions = this.testStatus.getMetadataLastSessions(this._dataHandler.filterState.metadata).map(([, session]) => session);
        this._sessionsKey = this.sessionsKey;
        this.gatherFromPhases();
    }

    // latest session per metadata, a re-run at the same commit counts as new
    // match by value, not MetadataRef identity: testStatus may belong to another stream (Health compare swap)
    private get sessionsKey() {
        return this.testStatus.getMetadataLastSessions(this._dataHandler.filterState.metadata).map(([, s]) => s.id).sort().join();
    }

    gatherFromPhases() {
        if (this._disposed) return;
        this._errorFingerprintsMap = new MapSet<string>();
        this._phasesWithError = new Set<TestPhaseRef>();
        if (!this.phases) {
            this._dataHandler.queryTestPhases(this.testStatus).then(() => this.gatherFromPhases());
        } else {
            this._latestSessions.forEach(session => {
                session.errorFingerprints?.forEach((phases, fingerprint) => {
                    const phaseSet = this._errorFingerprintsMap.get(fingerprint);
                    phases.forEach(key => {
                        const phaseRef = this.phases?.get(key);
                        if (!!phaseRef) {
                            this._phasesWithError.add(phaseRef);
                            phaseSet.add(phaseRef.id);
                        } else {
                            console.debug(`Missing phase ref for phase key: ${key}`);
                        }
                    });
                });
            });
            this.setUpdated();
        }
    }

    setSession(sessionId: string, meta: MetadataRef) {
        this._selectedSession = this.testStatus.sessions.get(meta)?.history.find(s => s.id == sessionId)
    }

    get focus(): TrackerFocus | undefined { return this._focus }

    setFocus(focus?: TrackerFocus) {
        if (focus === this._focus) return;
        this._focus = focus;
        // seeded ids remember their pre-seed value, restored on clear and saved meanwhile
        if (focus) {
            ['metadata', 'stream'].filter(id => !this._seededFilters.has(id)).forEach(id => this._preSeedValues.set(id, this._filterValues.get(id)));
            this._filterValues.set('metadata', new Set([focus.label]));
            this._filterValues.set('stream', new Set([focus.streamId]));
            this._seededFilters = new Set(['metadata', 'stream']);
        } else {
            this._seededFilters.forEach(id => {
                const previous = this._preSeedValues.get(id);
                if (previous) this._filterValues.set(id, previous); else this._filterValues.delete(id);
            });
            this._seededFilters.clear();
            this._preSeedValues.clear();
        }
        this.setUpdated();
    }

    // drops the metadata and stream seeds that hide the issue the tracker opened on, true once decided
    relaxFocusForIssue(issueKey: string): boolean {
        if (!this._seededFilters.has('metadata') && !this._seededFilters.has('stream')) return true;
        const issue = this.sidebarScopedIssues.find(i => i.key === issueKey);
        if (this.outcomesPending || !issue) return false;
        const selected = this._filterValues.get('metadata');
        const selectedStreams = this._filterValues.get('stream');
        const hidden = {
            metadata: this._seededFilters.has('metadata') && !!selected && !this.getIssueMetadata(issue).some(m => selected.has(metaLabelOf(m.getValues()))),
            stream: this._seededFilters.has('stream') && !!selectedStreams && selectedStreams.size > 0 && !this.getIssueStreamIds(issue).some(v => selectedStreams.has(v))
        };
        const keep = focusSeedIds(hidden);
        Array.from(this._seededFilters).filter(id => !keep.includes(id as 'metadata' | 'stream')).forEach(id => {
            const previous = this._preSeedValues.get(id);
            if (previous) this._filterValues.set(id, previous); else this._filterValues.delete(id);
            this._seededFilters.delete(id);
            this._preSeedValues.delete(id);
        });
        this.setUpdated();
        return true;
    }

    isFocusedPhase(phase: TestPhaseStatus): boolean {
        return !!this._focus && phase.testSession?.streamId === this._focus.streamId && !!phase.testMetadata && isFocusedMeta(this._focus, phase.testMetadata.getValues());
    }

    walkAllLatestPhaseOutcomes(callback: (phaseChain: TestPhaseOutcomeChain, chainEntry: TestPhaseOutcomeEntry) => void, phaseIds: string[], streamId?: string) {
        const outcomes = testIssueHandler.getAllLatestPhaseOutcomes(phaseIds, streamId);
        outcomes?.forEach((outcomeChains, ) => {
            outcomeChains.forEach(chain => {
                chain.chain.forEach(entry => callback(chain, entry));
            })
        });
    }

    getWorstPhaseOutcome(phaseIds: string[], streamId?: string) {
        const result = new TestPhaseOutcomeResult();
        this.walkAllLatestPhaseOutcomes((chain, entry) => {
            if (entry.isCurrent) result.add(entry.outcome, chain.meta);
        }, phaseIds, streamId);
        return result;
    }

    // reports the reproduced outcome first, then refines it for stale issues
    resolveIssueOutcome(issue: TestIssueType, isCancelled: () => boolean, onResult: (result: TestPhaseOutcomeResult) => void) {
        const fingerprints = issue.errorFingerprints;
        const isMatch = (entry: TestPhaseOutcomeEntry) => !!entry.errorFingerprint && fingerprints.some(f => f === entry.errorFingerprint);
        const phaseIds = issue.phases?.map(p => p.phaseId) ?? [];
        const matched = new TestPhaseOutcomeResult();
        // first match sets the outcome, metadata is every chain sharing it
        const firstOutcome = this.findFromLatestPhaseOutcomes((_, entry) => isMatch(entry), phaseIds)?.outcome;
        matched.outcome = firstOutcome ?? TestPhaseOutcome.Unknown;
        if (firstOutcome) {
            this.walkAllLatestPhaseOutcomes((chain, entry) => {
                if (isMatch(entry) && entry.outcome === firstOutcome && chain.meta && !matched.metadata.includes(chain.meta)) matched.metadata.push(chain.meta);
            }, phaseIds);
        }
        onResult(matched);
        if (this.getPhaseCount(issue) || !issue.phases?.length) return;

        const streams = [this.stream!, ...this.getAllOtherMainStreams()];
        const phases = this.getExpectedPhaseRefs(issue);
        // fetch none failing outcomes
        testIssueHandler.queryLatestOutcomes(streams, phases).then(() => {
            if (isCancelled()) return;
            // scan the current stream's latest results from related phases. And look for fingerprints or skipped outcome
            let possiblyReproduced = false;
            const sum = new TestPhaseOutcomeResult();
            this.walkAllLatestPhaseOutcomes((chain, entry) => {
                if (possiblyReproduced) return;
                if (!entry.isCurrent) return;
                if (!!entry.errorFingerprint || entry.outcome === TestPhaseOutcome.NotRun) {
                    possiblyReproduced = true;
                } else if (entry.outcome === TestPhaseOutcome.Skipped || entry.outcome === TestPhaseOutcome.Success) {
                    sum.add(entry.outcome, chain.meta);
                }
            }, phases.map(p => p.id), this.stream);
            if (!possiblyReproduced && sum.outcome !== TestPhaseOutcome.Unknown) onResult(sum);
        });
    }

    findFromLatestPhaseOutcomes(callback: (phaseChain: TestPhaseOutcomeChain, chainEntry: TestPhaseOutcomeEntry) => boolean, phaseIds: string[], streamId?: string) {
        const outcomes = testIssueHandler.getAllLatestPhaseOutcomes(phaseIds, streamId);
        let foundEntry: TestPhaseOutcomeEntry | undefined;
        outcomes?.forEach((outcomeChains, ) => {
            if (!!foundEntry) return;
            outcomeChains.some(chain => {
                chain.chain.some(entry => {
                    if (callback(chain, entry)) foundEntry = entry;
                    return !!foundEntry;
                });
                return !!foundEntry;
            })
        });
        return foundEntry;
    }

    getIssueMetadata(issue: TestIssueType): MetadataRef[] {
        return this.cachedIssueLookup(this._issueMetaCache, issue, () => {
            const fingerprints = issue.errorFingerprints;
            const metaSet = new Set<MetadataRef>();
            this.walkAllLatestPhaseOutcomes((chain, entry) => {
                if (chain.meta && !!entry.errorFingerprint && fingerprints.some(f => f === entry.errorFingerprint)) {
                    metaSet.add(chain.meta);
                }
            }, issue.phases?.map(p => p.phaseId) ?? []);
            return Array.from(metaSet);
        });
    }

    getIssueStreamIds(issue: TestIssueType): string[] {
        return this.cachedIssueLookup(this._issueStreamCache, issue, () => {
            const fingerprints = issue.errorFingerprints;
            const streamIds = new Set<string>();
            this.walkAllLatestPhaseOutcomes((_, entry) => {
                if (!!entry.errorFingerprint && fingerprints.some(f => f === entry.errorFingerprint)) {
                    streamIds.add(entry.streamId);
                }
            }, issue.phases?.map(p => p.phaseId) ?? []);
            return Array.from(streamIds);
        });
    }

    // an issue's prefetch identity: its key plus the phases it covers
    private prefetchToken(issue: TestIssueType) { return `${issue.key}|${issue.phases?.map(p => p.phaseId).join() ?? ''}`; }
    // also changes when the test's phases arrive or a failed prefetch is retried, so the prefetch effect re-fires
    get prefetchKey() { return `${this._showResolved}|${this.phases?.size ?? -1}|${this._retryEpoch}|${this.loadableIssues.map(i => this.prefetchToken(i)).join()}`; }

    // outcome-derived lookups are partial until all current issues are prefetched, and unusable if that failed
    get outcomesPending() {
        const loading = testIssueHandler.queryPhaseOutcomesLoading;
        const key = `${this.updated}|${loading}|${this.isKnownIssuesLoaded}|${this._unAcknowlegeIssues.length}|${this._knownIssues?.length}`;
        if (this._pendingCache?.key === key) return this._pendingCache.value;
        const value = loading || !this.isKnownIssuesLoaded || !this.phases
            || this.loadableIssues.some(issue => {
                const token = this.prefetchToken(issue);
                return !this._prefetchedTokens.has(token) || this._failedTokens.has(token);
            });
        this._pendingCache = { key, value };
        return value;
    }

    // cached by issue.updated and outcomes version; cleared while pending so partial results don't linger
    private cachedIssueLookup<T>(cache: Map<TestIssueType, { updated: number, version: number, value: T[] }>, issue: TestIssueType, compute: () => T[]): T[] {
        if (this.outcomesPending) {
            this._issueMetaCache.clear();
            this._issueStreamCache.clear();
            return compute();
        }
        const version = testIssueHandler.outcomesVersion;
        const hit = cache.get(issue);
        if (hit && hit.updated === issue.updated && hit.version === version) return hit.value;
        const value = compute();
        cache.set(issue, { updated: issue.updated, version, value });
        return value;
    }

    // walkAllLatestPhaseOutcomes only sees fetched outcomes; prefetch for the whole list so filters are accurate
    ensureIssuePhaseOutcomesLoaded() {
        // wait for known issues and phases: before that an empty phase list isn't "nothing to fetch"
        if (!this.isKnownIssuesLoaded || !this.phases) return;
        const todo = this.loadableIssues.filter(issue => !this._prefetchedTokens.has(this.prefetchToken(issue)));
        if (!todo.length) return;
        // marked up front: a failed query isn't retried until the next poll
        const tokens = todo.map(issue => this.prefetchToken(issue));
        tokens.forEach(t => this._prefetchedTokens.add(t));
        // queryLatestOutcomes uses one fetcher per call, so query per data version
        const byVersion = new Map<number, TestPhaseRef[]>();
        todo.flatMap(issue => this.getExpectedPhaseRefs(issue)).forEach(ref => {
            const group = byVersion.get(ref.version) ?? [];
            group.push(ref);
            byVersion.set(ref.version, group);
        });
        byVersion.values().forEach(phases => {
            testIssueHandler.queryLatestOutcomes([this.stream!, ...this.getAllOtherMainStreams()], phases)
                .catch(reason => {
                    console.error(`Failed to query latest phase outcomes: ${reason}`);
                    // outcome-based filters stay off for these issues rather than hide them on partial data
                    tokens.forEach(t => this._failedTokens.add(t));
                    this.setUpdated();
                });
        });
        this.setUpdated();
    }

    // re-arms failed prefetches so the next effect run retries them
    private retryFailedPrefetch() {
        if (!this._failedTokens.size) return;
        this._failedTokens.forEach(t => this._prefetchedTokens.delete(t));
        this._failedTokens.clear();
        this._retryEpoch++;
        this.setUpdated();
    }

    // Gather phase results for the issue's phases, picking chain entries and phases via the given predicates.
    private async collectPhaseStatus(
        issue: TestIssueType,
        selectEntry: (entry: TestPhaseOutcomeEntry) => boolean,
        selectPhase: (phase: TestPhaseStatus) => boolean
    ) {
        const phaseIds = new Set(issue.phases?.map(p => p.phaseId));
        if (!phaseIds.size || !this.phases) return [];

        const outcomes = testIssueHandler.getAllLatestPhaseOutcomes(Array.from(phaseIds));

        const testDataIds = new Set<string>();
        outcomes.forEach(phaseMeta => {
            phaseMeta.forEach(phase => {
                phase.chain.forEach(entry => {
                    if (!phase.meta || !entry || !selectEntry(entry)) return;
                    const testDataId = entry.testDataId
                        ?? this.testStatus.sessions.get(phase.meta)?.history.find(s => s.commitId === entry.commitId)?.testDataId;
                    if (testDataId) {
                        testDataIds.add(testDataId);
                    }
                });
            });
        });

        const sessions = await Promise.all(
            Array.from(testDataIds).map(testDataId => this._dataHandler.queryTestData(testDataId))
        );

        return sessions.flatMap(session => session?.phases
                        .filter(p => selectPhase(p)
                                        && !!this.phases?.get(p.key)
                                        && phaseIds.has(this.phases.get(p.key)!.id)) ?? []);
    }

    async findAllPhaseStatus(issue: TestIssueType) {
        const fingerprints = new Set(issue.errorFingerprints);
        return this.collectPhaseStatus(issue,
            entry => !!entry.errorFingerprint && fingerprints.has(entry.errorFingerprint),
            p => !!p.errorFingerprint && fingerprints.has(p.errorFingerprint));
    }

    async findFirstPhaseStatus(issue: TestIssueType, fingerprints?: string[]) {
        // find a phase that reported the same failure
        fingerprints = !fingerprints? issue.errorFingerprints : fingerprints;
        let phaseKey : string | undefined;
        const testdataId = this._latestSessions.find(session => {
            if (!session.errorFingerprints) return false;
            phaseKey = session.errorFingerprints.entries()
                        .find(([e,]) => fingerprints.indexOf(e) >= 0)?.[1]
                            .find(key => {
                                const phase = this.phases?.get(key);
                                return !!phase && issue.matchPhase(phase.id);
                            }
                        );
            return !!phaseKey;
        })?.testDataId;
        if (!!testdataId) {
            // navigate to phase details
             const details = await this._dataHandler.queryTestData(testdataId);
             if (!details) return;
            const phaseDetails = details.phases.find(p => p.key === phaseKey);
            return phaseDetails;
        }
    }

    async fetchErrorSummary(issue: TestIssueType, fingerprints?: string[]) {
        const key = `${issue.key}${!fingerprints? '' : fingerprints.join()}`;
        if (this._cached_summary.has(key)) {
            return this._cached_summary.get(key)!;
        }
        const phaseDetails = await this.findFirstPhaseStatus(issue, fingerprints);
        if (!phaseDetails) return;
        const events = await phaseDetails.fetchEventStream();
        if (!events) return;
        // aggregate the message, stopping once the cap is reached
        const messages: string[] = [];
        for (const e of events) {
            if (e.level !== EventLevel.Critical && e.level !== EventLevel.Error) continue;
            messages.push(e.message.slice(0, maxSizeOfErrorEvent));
            if (messages.length >= maxNumberOfErrorEvents) break;
        }
        const message = messages.join('\n');
        this._cached_summary.set(key, message);
        return message;
    }

    setKnownIssues(issues: TestIssueProxy[]) {
        this._knownIssues = issues;
        this.updateUnAcknowledgeIssues();
        this.queryExternalIssueStates();
    }

    private queryExternalIssueStates(force?: boolean) {
        if (!dashboard.externalIssueService || !this.stream) return Promise.resolve();
        const keys = Array.from(new Set(this._knownIssues?.map(issue => issue.externalIssueKey).filter((key): key is string => !!key) ?? []));
        if (!keys.length) return Promise.resolve();
        return testIssueHandler.queryExternalIssues(this.stream, keys, force)
            .catch(reason => console.error(`Failed to query external issue states: ${reason}`));
    }

    // pass onClash to adopt an issue somebody else already acknowledged instead of posting a duplicate
    async acknowledgeIssue(issue: TestIssue, onClash?: (existing: TestIssueProxy, message: string) => void) {

        if (!!onClash) {
            const existing = await this.findAcknowledgedClash(issue);
            if (!!existing) {
                const kept = this.carryOverToAdopted(issue, existing);
                let saveFailed = false;
                if (existing.isDirty) {
                    // keep the adopt itself succeeding, a rejected carry over only drops the staged fields
                    saveFailed = !await existing.commit().catch(() => false);
                    if (saveFailed) existing.revert();
                }
                // resync from storage, the clash query may have brought in more than the clash
                this.setKnownIssues(testIssueHandler.getAllIssuesByTestId(this.testStatus.test.id));
                onClash(existing, [
                        `Already acknowledged as ${existing.displayName}.`,
                        !kept.length? undefined : `Kept its ${kept.join(' and ')}.`,
                        !saveFailed? undefined : "Failed to apply your changes to it."
                    ].filter(part => !!part).join(' '));
                return existing;
            }
        }

        const newProxy = await testIssueHandler.post(issue, this.testStatus.test);
        if(!!newProxy) {
            this._knownIssues?.splice(0, 0, newProxy);
            this.setUpdated();
            this.removeUnAcknowledgeIssue(issue);
        }
        return newProxy;
    }

    // somebody may have acknowledged the same failure since the last pulse, a fingerprint scoped query is never cached
    private async findAcknowledgedClash(issue: TestIssue) {

        const phaseIds = (issue.phases ?? []).map(p => p.phaseId);
        if (!issue.errorFingerprints.length || !phaseIds.length) return;

        await testIssueHandler.query(undefined, undefined, issue.errorFingerprints);

        // only a full cover is a duplicate, a partial one is a distinct issue the post still has to create
        return testIssueHandler.getAllIssuesByTestId(this.testStatus.test.id).find(known =>
                issue.errorFingerprints.every(fingerprint => known.matchFingerprint(fingerprint))
                && phaseIds.every(phaseId => known.matchPhase(phaseId)));
    }

    // fill the blanks only, whoever acknowledged first keeps their edits. returns what was left alone
    private carryOverToAdopted(issue: TestIssue, existing: TestIssueProxy) {

        const kept: string[] = [];

        if (!!issue.summary && issue.summary !== existing.summary) {
            if (!existing.summary) { existing.summary = issue.summary } else { kept.push("summary") }
        }
        if (!!issue.notes && issue.notes !== existing.notes) {
            if (!existing.notes) { existing.notes = issue.notes } else { kept.push("notes") }
        }
        if (!!issue.externalIssueKey && issue.externalIssueKey !== existing.externalIssueKey) {
            if (!existing.externalIssueKey) {
                existing.externalIssueKey = issue.externalIssueKey;
            } else {
                kept.push(`${dashboard.externalIssueService?.name ?? "external"} key ${existing.externalIssueKey}`);
            }
        }
        if (!!issue.jobIssueIds?.length) {
            const merged = new Set(existing.jobIssueIds ?? []);
            issue.jobIssueIds.forEach(id => merged.add(id));
            if (merged.size !== (existing.jobIssueIds?.length ?? 0)) existing.jobIssueIds = Array.from(merged);
        }

        return kept;
    }

    async disbandIssue(issue: TestIssueType): Promise<boolean> {
        if (isTestIssueProxy(issue)) {
            // unlink issue
            if (!await issue.disband()) {
                // keep the issue listed and drop the staged empty phases when the post is rejected
                issue.revert();
                return false;
            }

            if (!!issue.id) {
                console.debug(`Test issue ${issue.displayName} id was not reset after disband`);
            }
            this.removeKnownIssue(issue as TestIssueProxy);
        } else {
            this.removeUnAcknowledgeIssue(issue as TestIssue);
        }
        return true;
    }

    private removeKnownIssue(issue: TestIssueProxy) {
        const index = this._knownIssues?.indexOf(issue);
        if (index !== undefined && index >= 0) {
            this._knownIssues?.splice(index, 1);
            this.updateUnAcknowledgeIssues();
        }
    }

    private removeUnAcknowledgeIssue(issue: TestIssue) {
        const index = this._unAcknowlegeIssues.indexOf(issue);
        if (index >= 0) {
            this._unAcknowlegeIssues?.splice(index, 1);
            this.setUpdated();
        }
    }

    updateUnAcknowledgeIssues() {
        this._unAcknowlegeIssues = this.errorFingerprints.entries().map(([fingerprint, phases]) => {
                const matchingKnownIssues = this._knownIssues?.filter(k => k.matchFingerprint(fingerprint));
                if (!matchingKnownIssues) return;
                const unMatchedPhases = phases.values().filter(pid => !matchingKnownIssues.some(k => k.matchPhase(pid))).toArray();
                if (!unMatchedPhases.length) return;
                if (!!this._unAcknowlegeIssues) {
                    // look if previous un-acknowledge issue list does contain the fingerprint.
                    const issue = this._unAcknowlegeIssues.find(i => i.isExactMatch(fingerprint, unMatchedPhases));
                    if (!!issue) return issue;
                }
                const issue = new TestIssue([fingerprint]);
                issue.phases = unMatchedPhases.map(phaseId => ({ testId: this.testStatus.test.id, phaseId: phaseId }));
                return issue;
            }).filter(i => !!i).toArray();
        this.setUpdated();
    }

    openPhaseView(phase: TestPhaseStatus) {
        // the tracker dialog would otherwise stay over the phase view
        this._dataHandler.removeSearchParam(ISSUE_PARAM);
        this._dataHandler.removeSearchParam(ISSUES_PARAM);
        this._dataHandler.setSearchParam('session', phase.testDataId);
        this._dataHandler.setSearchParam('phase', phase.key);
    }

    getAllStreamsWithResult() {
        return this._dataHandler.getStreamsWithTest(this.testStatus.test);
    }

    getAllProjectsWithResult() {
        const streams = this.getAllStreamsWithResult();
        const projects = new Set(
            streams
                .map(s => projectStore.projectByStreamId(s))
                .filter(p => !!p)
        );
        const asArray = Array.from(projects);
        this._projectStreamColors.setDomain(asArray.map(p => p.name).concat(streams.map(s => projectStore.streamById(s)?.name ?? s)));
        return asArray;
    }

    getAllOtherMainStreams() {
        const statusProject = projectStore.projectByStreamId(this._dataHandler.stream!);
        return this.getAllProjectsWithResult()
                .filter(p => p !== statusProject)
                .map(p => p.streams!.find(s => s.name === 'Main')?.id ?? p.streams!.at(0)!.id);
    }

    setOnFilterChangeCallback(callback?: (testId: string, filters: string[]) => void) {
        this._onFilterChangeCallback = callback;
    }
    triggerOnFilterChangeCallback(testId: string, filters: string[]) {
        this._onFilterChangeCallback?.(testId, filters);
    }

    setOnDismissCallback(callback?: () => void) {
        this._onDismissCallback = callback;
    }
    triggerOnDismissCallback() {
        this._onDismissCallback?.();
    }

    get phases() { return this.testStatus.test.phases }

    getExpectedPhaseRefs(issue: TestIssueType): TestPhaseRef[] {
        const refs = this.phases;
        return (issue.phases ?? []).map(p => refs?.values().find(ref => ref.id === p.phaseId)).filter(ref => !!ref);
    }

    // Phases still reproducing in the latest session; 0 = stale.
    getPhaseCount(issue: TestIssueType): number {
        const phaseIds = issue.errorFingerprints
            .reduce((set, fingerprint) => this.errorFingerprints.has(fingerprint)? set.union(this.errorFingerprints.get(fingerprint)) : set, new Set<string>());
        return phaseIds.values().filter(pid => issue.matchPhase(pid)).toArray().length;
    }

    // Acked issues on this New issue's phase, stale now but reproduced within window (drifted fingerprint).
    getRelatedStaleIssues(issue: TestIssueType): TestIssueProxy[] {
        const phaseIds = new Set((issue.phases ?? []).map(p => p.phaseId));
        if (!phaseIds.size) return [];

        const seen = new Set<string>();
        const related: TestIssueProxy[] = [];
        const allOtherIssues = this.allIssues.filter(i => i !== issue);
        phaseIds.forEach(phaseId => {
            const recentFingerprints = new Set<string>();
            testIssueHandler.getAllLatestPhaseOutcomes([phaseId]).get(phaseId)?.forEach(
                chain => chain.chain.forEach(entry => { if (entry.errorFingerprint) recentFingerprints.add(entry.errorFingerprint); })
            );
            allOtherIssues.forEach(known => {
                if (!known.phases?.some(p => p.phaseId === phaseId)) return;
                if (seen.has(known.key)) return;
                if (!known.errorFingerprints.some(f => recentFingerprints.has(f))) return;
                seen.add(known.key);
                related.push(known as TestIssueProxy);
            });
        });
        return related;
    }
    get latestSessions() { return this._latestSessions }
    get selectedSession() { return this._selectedSession }
    get errorFingerprints() { return this._errorFingerprintsMap }
    get phasesWithError() { return this._phasesWithError }
    get dataHandler() { return this._dataHandler }
    get knownIssues() { return this._knownIssues }
    get unAcknowlegeIssues() { return this._unAcknowlegeIssues }
    get allIssues(): TestIssueType[] { return !this.knownIssues? [] : [...this.unAcknowlegeIssues, ...this.knownIssues] }

    // stale known issues are only loaded with Show resolved
    isIssueLoadable(issue: TestIssueType): boolean {
        return !this.isStaleHidden(issue) || this._pinnedKeys.has(issue.key);
    }

    private isStaleHidden(issue: TestIssueType): boolean {
        return !this._showResolved && issue.isProxy && this.getPhaseCount(issue) === 0;
    }

    // true when the current filters would drop the issue if it were not pinned
    isIssueHidden(issue: TestIssueType): boolean {
        return !this.inSidebarScope(issue) || !this.passesIssueFilters(issue);
    }

    // pinned issues stay listed while selected, even when filtered out, returns true if any was newly pinned
    pinIssues(issues: TestIssueType[]): boolean {
        const added = issues.filter(i => !this._pinnedKeys.has(i.key));
        if (!added.length) return false;
        added.forEach(i => this._pinnedKeys.add(i.key));
        this.setUpdated();
        return true;
    }
    // pinned becomes exactly the selection, the list only refilters when a hidden issue enters or leaves
    syncPinnedIssues(selected: TestIssueType[]) {
        let all: TestIssueType[] | undefined;
        const isHidden = (key: string) => {
            const issue = selected.find(i => i.key === key) ?? (all ??= this.allIssues).find(i => i.key === key);
            return !!issue && this.isIssueHidden(issue);
        };
        const plan = planPinSync(this._pinnedKeys, selected.map(i => i.key), isHidden);
        plan.added.forEach(key => this._pinnedKeys.add(key));
        plan.dropped.forEach(key => this._pinnedKeys.delete(key));
        if (plan.listChanged) this.setUpdated();
    }
    get resolvedIssueCount() { return this.knownIssues?.filter(issue => this.getPhaseCount(issue) === 0).length ?? 0 }
    get loadableIssues(): TestIssueType[] { return this.allIssues.filter(issue => this.isIssueLoadable(issue)) }

    // known issues aren't session-derived, so the sidebar platform filter is applied here
    get sidebarScopedIssues(): TestIssueType[] {
        return this.allIssues.filter(i => this._pinnedKeys.has(i.key) || this.inSidebarScope(i));
    }

    private inSidebarScope(issue: TestIssueType): boolean {
        const sidebarMeta = this._dataHandler.filterState.metadata;
        if (!sidebarMeta || sidebarMeta.size === 0) return true;
        // platform unknown until outcomes are in
        if (this.outcomesPending) return true;
        return this.getIssueMetadata(issue).some(m => m.isMatch(sidebarMeta));
    }

    // stale known issue whose related phases all latest-succeeded (Skipped doesn't count)
    isIssueResolved(issue: TestIssueType): boolean {
        if (!issue.isProxy || !issue.phases?.length) return false;
        // session updates change the phase count, outcomes are partial while pending
        const version = testIssueHandler.outcomesVersion;
        const hit = this._issueResolvedCache.get(issue);
        if (hit && hit.updated === issue.updated && hit.version === version && hit.contextUpdated === this.updated) return hit.value;
        const value = this.computeIssueResolved(issue);
        if (!this.outcomesPending) this._issueResolvedCache.set(issue, { updated: issue.updated, version, contextUpdated: this.updated, value });
        return value;
    }

    private computeIssueResolved(issue: TestIssueType): boolean {
        if (this.getPhaseCount(issue)) return false;
        let seen = false;
        let noResult = false;
        let resolved = true;
        this.walkAllLatestPhaseOutcomes((_, entry) => {
            if (!entry.isCurrent) return;
            // Unknown is a no-result placeholder, the phase was fetched but didn't run in this stream
            if (entry.outcome === TestPhaseOutcome.Unknown) { noResult = true; return; }
            seen = true;
            if (entry.outcome !== TestPhaseOutcome.Success || !!entry.errorFingerprint) resolved = false;
        }, this.getExpectedPhaseRefs(issue).map(p => p.id), this.stream);
        return (seen || noResult) && resolved;
    }

    get filteredIssues(): TestIssueType[] {
        return this.allIssues.filter(i => this._pinnedKeys.has(i.key) || !this.isIssueHidden(i));
    }

    private passesIssueFilters(issue: TestIssueType): boolean {
        const pending = this.outcomesPending;
        if (this.isStaleHidden(issue) || !(pending || this._showResolved || !this.isIssueResolved(issue))) return false;
        return issueFilterDefs.every(def => {
            if (pending && def.needsOutcomes) return true;
            const values = def.getValues(issue, this);
            if (def.kind === 'text') {
                const text = (this._filterText.get(def.id) ?? '').trim().toLowerCase();
                if (!text) return true;
                return values.some(v => v.toLowerCase().includes(text));
            }
            const selected = this._filterValues.get(def.id);
            if (!selected || selected.size === 0) return true;
            return values.some(v => selected.has(v));
        });
    }

    // proxies keep their summary only in the fetch cache
    getIssueSummaryTexts(issue: TestIssueType): string[] {
        return [issue.summary, this._cached_summary.get(issue.key)].filter((s): s is string => !!s);
    }

    // filtered out rows never render, so fetch their summary for the search
    async ensureSummariesForSearch() {
        // the summary lookup needs the outcomes
        if (!this.isKnownIssuesLoaded || this.outcomesPending || !(this._filterText.get('summary') ?? '').trim()) return;
        const todo = this.sidebarScopedIssues.filter(i => this.isIssueLoadable(i) && !i.summary && !this._cached_summary.has(i.key) && !this._summaryRequested.has(i.key));
        if (!todo.length) return;
        todo.forEach(i => this._summaryRequested.add(i.key));
        const batchSize = 8;
        for (let i = 0; i < todo.length && !this._disposed; i += batchSize) {
            await Promise.all(todo.slice(i, i + batchSize).map(async issue => {
                const message = await this.fetchErrorSummary(issue).catch(() => undefined);
                // retry empty results a few times, some issues never have one
                const attempts = (this._summaryAttempts.get(issue.key) ?? 0) + 1;
                this._summaryAttempts.set(issue.key, attempts);
                if (message === undefined && attempts < maxSummaryAttempts) this._summaryRequested.delete(issue.key);
            }));
            this.setUpdated();
        }
    }

    setFilterValues(filterId: string, values: string[]) {
        this._filterValues.set(filterId, new Set(values));
        this._seededFilters.delete(filterId);
        this._preSeedValues.delete(filterId);
        this.saveFilterState();
        this.setUpdated();
    }
    setFilterText(filterId: string, text: string) {
        this._filterText.set(filterId, text);
        this.saveFilterState();
        this.setUpdated();
    }
    get showResolved() { return this._showResolved }
    setShowResolved(value: boolean) {
        this._showResolved = value;
        this.saveFilterState();
        this.setUpdated();
    }
    getFilterValues(filterId: string): Set<string> { return this._filterValues.get(filterId) ?? new Set(); }
    getFilterText(filterId: string): string { return this._filterText.get(filterId) ?? ''; }
    clearFilters() {
        this._filterValues.clear();
        this._filterText.clear();
        this._showResolved = false;
        this._seededFilters.clear();
        this._preSeedValues.clear();
        this.saveFilterState();
        this.setUpdated();
    }

    // in-memory only: kept across navigation, lost on full refresh
    private saveFilterState() {
        const values = savedFilterValues(this._filterValues, this._seededFilters, this._preSeedValues);
        userStorage.setItem(StoreKey.IssueFilterState, { values, text: new Map(this._filterText), showResolved: this._showResolved });
    }
    get hasActiveFilters() {
        return this._showResolved || this._filterValues.values().some(s => s.size > 0) || this._filterText.values().some(t => !!t.trim());
    }
    get isKnownIssuesLoaded() { return !!this._knownIssues }
    get duplicateIssueGroups(): TestIssueProxy[][] {
        // a shared fingerprint with one issue's phases covering the other's, most likely two users acknowledging at once
        const issues = this._knownIssues?.filter(known => !!known.errorFingerprints.length && !!known.phases?.length) ?? [];
        const phaseSets = new Map(issues.map(known => [known, new Set(known.phases!.map(p => p.phaseId))]));

        // union find, a chain of covering issues collapses into a single group
        const parents = issues.map((_, index) => index);
        const find = (index: number): number => {
            while (parents[index] !== index) {
                parents[index] = parents[parents[index]];
                index = parents[index];
            }
            return index;
        };

        // only issues sharing a fingerprint can pair, so walk those buckets rather than every pair
        const byFingerprint = new MapSet<number>();
        issues.forEach((known, index) => known.errorFingerprints.forEach(f => byFingerprint.get(f).add(index)));

        byFingerprint.entries().forEach(([, bucket]) => {
            const indexes = Array.from(bucket);
            for (let a = 0; a < indexes.length; a++) {
                for (let b = a + 1; b < indexes.length; b++) {
                    const [rootA, rootB] = [find(indexes[a]), find(indexes[b])];
                    // already the same group, another fingerprint linked them
                    if (rootA === rootB) continue;
                    const setA = phaseSets.get(issues[indexes[a]])!;
                    const setB = phaseSets.get(issues[indexes[b]])!;
                    const [smaller, larger] = setA.size <= setB.size? [setA, setB] : [setB, setA];
                    if (!smaller.isSubsetOf(larger)) continue;
                    parents[rootB] = rootA;
                }
            }
        });

        const groups = new Map<number, TestIssueProxy[]>();
        issues.forEach((known, index) => {
            const root = find(index);
            groups.set(root, [...(groups.get(root) ?? []), known]);
        });
        // widest first, the covering issue names the group and is the natural merge target
        return groups.values()
            .filter(group => group.length > 1)
            .map(group => group.sort((a, b) => phaseSets.get(b)!.size - phaseSets.get(a)!.size))
            .toArray();
    }

    get projectStreamColors() { return this._projectStreamColors }
    get stream() { return this._dataHandler.stream }
    get hasOnFilterChangeCallback() { return this._onFilterChangeCallback !== undefined }
    // every phase of the test
    get phaseIds() { return this.phases?.values().map(p => p.id).toArray() ?? [] }

    // updated and setUpdated come from PollBase
    subscribeUpdate() {
        this.subscribe();
    }

    // not keyed on isDirty, a rejected save stays staged and would pause forever
    get isRefreshPaused() {
        return this.refreshPaused > 0;
    }

    @observable
    refreshing: boolean = false;
    @action
    private setRefreshing(value: boolean) {
        this.refreshing = value;
    }

    // only a completed refresh moves it, so it keeps growing while paused
    @observable
    lastRefreshDate: Date = new Date();
    @action
    private setLastRefreshDate() {
        this.lastRefreshDate = new Date();
    }

    @observable
    refreshPaused: number = 0;
    @action
    pauseRefresh() {
        this.refreshPaused += 1;
    }
    @action
    resumeRefresh() {
        if (this.refreshPaused > 0) this.refreshPaused -= 1;
        // run the owed pulse now the user is done
        if (!this.isRefreshPaused && this._queuedRefresh) this.requestRefresh();
    }

    get phaseQueryLoading() { return this._dataHandler.phaseQueryLoading }
    get testDataQueryLoading() { return this._dataHandler.testDataQueryLoading }
    get queryLoading() { return this._dataHandler.queryLoading }
    get subQueryLoading() { return this._dataHandler.subQueryLoading }

    testStatus: TestMetaStatus;

    private _dataHandler: TestDataHandler;
    private _latestSessions: TestSessionResult[];
    private _selectedSession?: TestSessionResult;
    private _errorFingerprintsMap: MapSet<string>;
    private _phasesWithError: Set<TestPhaseRef>;
    private _unAcknowlegeIssues: TestIssue[];
    private _knownIssues?: TestIssueProxy[];
    private _filterValues: Map<string, Set<string>>;
    private _filterText: Map<string, string>;
    private _showResolved: boolean;
    private _pinnedKeys = new Set<string>();
    private _focus?: TrackerFocus;
    private _seededFilters = new Set<string>();
    private _preSeedValues = new Map<string, Set<string> | undefined>();
    private _summaryRequested = new Set<string>();
    private _summaryAttempts = new Map<string, number>();
    private _prefetchedTokens = new Set<string>();
    private _failedTokens = new Set<string>();
    private _retryEpoch = 0;
    private _pendingCache?: { key: string, value: boolean };
    private _issueMetaCache = new Map<TestIssueType, { updated: number, version: number, value: MetadataRef[] }>();
    private _issueStreamCache = new Map<TestIssueType, { updated: number, version: number, value: string[] }>();
    private _issueResolvedCache = new Map<TestIssueType, { updated: number, version: number, contextUpdated: number, value: boolean }>();
    private _onFilterChangeCallback?: (testId: string, filters: string[]) => void;
    private _onDismissCallback?: () => void;

    private _cached_summary: Map<string, string>;
    private _projectStreamColors: DomainNameColors;
    // latest sessions the phase outcomes were refreshed against
    private _sessionsKey: string = "";
    // lets a manual refresh through while paused
    private _forcedRefresh: boolean = false;
    // owed pulse, runs on resume
    private _queuedRefresh: boolean = false;
    // set once the view is gone
    private _disposed: boolean = false;
}
