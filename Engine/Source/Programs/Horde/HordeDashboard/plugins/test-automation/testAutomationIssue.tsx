// Copyright Epic Games, Inc. All Rights Reserved.

import { CommandBar, CommandBarButton, DefaultButton, DetailsList, DetailsListLayoutMode, Dialog, DialogFooter, DialogType, DirectionalHint, FontIcon, HoverCard, HoverCardType, IColumn, ICommandBarItemProps, IconButton, IContextualMenuItem, IDetailsHeaderProps, IDetailsRowProps, IPage, IPlainCardProps, IRenderFunction, Label, Link, List, mergeStyles, mergeStyleSets, MessageBar, MessageBarType, Modal, PrimaryButton, ScrollablePane, ScrollToMode, Selection, SelectionMode, Spinner, SpinnerSize, Stack, Sticky, StickyPositionType, Text, TextField, TooltipHost } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { defaultQueryWeeks, MetadataRef, TestDataHandler, TestMetaStatus, TestPhaseRef, TestPhaseStatus, TestSessionResult } from "./testData";
import { MapSet, TestIssue, TestIssueProxy, TestIssueType, TestPhaseOutcomeChain, TestPhaseOutcomeEntry, isTestIssueProxy, testIssueHandler } from "./testIssue";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { EditableTextField, getPhaseOutcomeColor, getStatusColors, DomainNameColors, userNavData, getPhaseOutcomeRate } from "./testAutomationCommon";
import { projectStore } from "horde/backend/ProjectStore";
import { action, makeObservable, observable } from "mobx";
import { StreamData } from "horde/backend/Api";
import { EventLevel } from "./testEventsModel";
import { PollBase } from "horde/backend/PollBase";
import { getHordeTheme } from "horde/styles/theme";
import { getHordeStyling } from "horde/styles/Styles";
import { TestPhaseOutcome } from "./api";
import { PhaseEventsPane } from "./testAutomationEvents";
import { JobContext } from "./phaseCompare";
import { ChangeButton } from "horde/components/ChangeButton";
import { msecToElapsed } from "horde/base/utilities/timeUtils";

const issueListHeaderHeight = 42;
const maxNumberOfErrorEvents = 5;
const maxSizeOfErrorEvent = 300;
const maxDays = defaultQueryWeeks * 7;
// pulse cadence, matching Build Health's step outcome table
const testIssueRefreshTime = 120000;

const sectionTitleBackground = () => dashboard.darktheme? "#67676722" : "#8f8f8f68";
const sectionTitleEdge = () => dashboard.darktheme ? getHordeStyling().modeColors.background + "cb" : "#c4c3c3cb";

const issueStyles = {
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
const getCustomClasses = () => {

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

type IssueNavInfo = { issueKey?: string, selectedKeys?: string[] };
const issueNavInfoKey = 'issueNavInfo';

class TestIssueContext extends PollBase {
    constructor(handler: TestDataHandler, status: TestMetaStatus) {
        super(testIssueRefreshTime);
        this._dataHandler = handler;
        this.testStatus = status;
        this._unAcknowlegeIssues = [];
        this._cached_summary = new Map();
        this._projectStreamColors = new DomainNameColors();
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
            this.init();
            this.setLastRefreshDate();
        } finally {
            this.setRefreshing(false);
        }
    }

    init() {
        this._latestSessions = this.testStatus.getMetadataLastSessions().map(([, session]) => session);
        this._sessionsKey = this.sessionsKey;
        this.gatherFromPhases();
    }

    // latest session per metadata, a re-run at the same commit counts as new
    private get sessionsKey() {
        return this.testStatus.getMetadataLastSessions().map(([, s]) => s.id).sort().join();
    }

    gatherFromPhases() {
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

    walkAllLatestPhaseOutcomes(callback: (phaseChain: TestPhaseOutcomeChain, chainEntry: TestPhaseOutcomeEntry) => void, phaseIds: string[], streamId?: string) {
        const outcomes = testIssueHandler.getAllLatestPhaseOutcomes(phaseIds, streamId);
        outcomes?.forEach((outcomeChains, ) => {
            outcomeChains.forEach(chain => {
                chain.chain.forEach(entry => callback(chain, entry));
            })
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
        // aggregate the message
        let count = 0;
        const message = events.filter(
                                e => (e.level === EventLevel.Critical || e.level === EventLevel.Error)
                                    && count++ < maxNumberOfErrorEvents
                            ).map(e => e.message.slice(0, maxSizeOfErrorEvent)).join('\n');
        this._cached_summary.set(key, message);
        return message;
    }

    setKnownIssues(issues: TestIssueProxy[]) {
        this._knownIssues = issues;
        this.updateUnAcknowledgeIssues();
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
        this._dataHandler.setSearchParam('session', phase.testSession!.testDataId!);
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
    get knownIssues() { return this._knownIssues }
    get unAcknowlegeIssues() { return this._unAcknowlegeIssues }
    get allIssues(): TestIssueType[] { return !this.knownIssues? [] : [...this.unAcknowlegeIssues, ...this.knownIssues] }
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

const onRenderDetailsHeader: IRenderFunction<IDetailsHeaderProps> = (props, defaultRender) => {
    if (!props || !defaultRender) {
        return null;
    }
    return (
        <Sticky stickyPosition={StickyPositionType.Header}>
            {defaultRender({ ...props, styles: { root: { paddingTop: 1 } } })}
        </Sticky>
    );
}

// Find the nearest scrollable ancestor of `from` (up to and including `boundary`). Avoids depending on
// Fluent's internal ScrollablePane class names, which aren't exposed through its public ref interface.
const findScrollableAncestor = (from: HTMLElement, boundary: HTMLElement): HTMLElement | null => {
    let el: HTMLElement | null = from.parentElement;
    while (el) {
        const overflowY = getComputedStyle(el).overflowY;
        if ((overflowY === 'auto' || overflowY === 'scroll') && el.scrollHeight > el.clientHeight) {
            return el;
        }
        if (el === boundary) break;
        el = el.parentElement;
    }
    return null;
};

const onRenderRowFactory = (context: TestIssueContext, onClick?: (item?: TestIssueType) => void, registerRow?: (key: string, el: HTMLElement | null) => void) => {
    const onRenderRow: IRenderFunction<IDetailsRowProps> = (props, defaultRender) => {
        if (!props || !defaultRender) {
            return null;
        }
        const item = props.item as TestIssueType;
        const isAlt = props.itemIndex % 2 === 0;
        const theme = getHordeTheme();
        const highlightColor = isAlt? theme.palette.neutralLighter:theme.palette.themeLight;
        return (
            <div ref={(el) => { registerRow?.(item.key, el); }}>
                <Stack onClick={(ev: React.MouseEvent) => {
                    const el = ev.target as HTMLElement;
                    const isCheckbox = !!el.closest('[data-selection-toggle="true"]');
                    if (isCheckbox) return;
                    onClick?.(item);
                }} styles={{
                    root: {
                        marginBottom: 6,
                        borderLeft: `3px solid ${highlightColor}`,
                        borderRadius: 3,
                        selectors: {
                            ':has(.is-selected)' : {borderLeft: `3px solid ${theme.palette.neutralDark}`}
                        }
                    }
                }}>
                    {defaultRender(props)}
                </Stack>
            </div>
        );
    }

    return onRenderRow;
}

// Select + focus rows in the list, then open the first in the detail panel.
type NavigateToIssueFn = (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void;

// pulse state, elapsed since last update, click to refresh
const TestIssueRefreshIndicator: React.FC<{ statusContext: TestIssueContext }> = observer(({ statusContext }) => {
    const [, setTick] = useState<number>(0);
    const [hovered, setHovered] = useState<boolean>(false);

    // isKnownIssuesLoaded is not observable, so track updated or the spinner never clears
    statusContext.subscribeUpdate();

    // this panel only, the handler wide query flags cover the whole page and would spin on unrelated work
    const busy = statusContext.refreshing || !statusContext.isKnownIssuesLoaded || testIssueHandler.queryPhaseOutcomesLoading;
    const showElapsed = hovered && !busy;

    // re-render each second to move the elapsed time, only while it shows
    useEffect(() => {
        if (!showElapsed) return;
        const tickId = setInterval(() => setTick(t => t + 1), 1000);
        return () => clearInterval(tickId);
    }, [showElapsed]);

    const theme = getHordeTheme();
    const paused = statusContext.isRefreshPaused;
    const rate = useMemo(() => msecToElapsed(testIssueRefreshTime, true, true), []);
    const elapsed = Math.max(0, Math.round((Date.now() - statusContext.lastRefreshDate.getTime())));

    return <TooltipHost content={`Refresh rate: ${rate} - Click to refresh`} directionalHint={DirectionalHint.bottomRightEdge}>
                <Stack horizontal verticalAlign="center" tokens={{childrenGap: 6}}
                    style={{
                        border: `1px solid ${theme.palette.neutralQuaternary}`,
                        borderRadius: 12,
                        padding: '3px 10px',
                        cursor: busy? 'wait' : 'pointer',
                        userSelect: 'none',
                        backgroundColor: theme.palette.neutralLighter
                    }}
                    onClick={busy? undefined : () => statusContext.requestRefresh()}
                    onMouseEnter={() => setHovered(true)}
                    onMouseLeave={() => setHovered(false)}>
                    {!busy &&
                        <FontIcon
                            iconName={paused? "CirclePause" : "SyncStatusSolid"}
                            style={{ fontSize: 14, color: paused? theme.palette.neutralTertiary : getStatusColors().get(StatusColor.Success) }} />
                    }
                    {busy && <Spinner size={SpinnerSize.xSmall} />}
                    <Text style={{ fontSize: 9, color: theme.palette.neutralPrimary }}>{paused? "Paused" : busy? "Refreshing" : "Updated"}</Text>
                    {showElapsed &&
                        <Text style={{ fontSize: 9, textAlign: 'right', color: theme.palette.neutralSecondary }}>{msecToElapsed(elapsed, true, true)} ago</Text>
                    }
                </Stack>
            </TooltipHost>
});

const TestIssuesView: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, onFilterChange?: (testId: string, filters: string[]) => void, onDismiss?: () => void, onSelect?: (issue?: TestIssueType, context?: TestIssueContext, force?: boolean) => void, navigateRef?: React.MutableRefObject<NavigateToIssueFn | undefined> }> = observer(({handler, status, sessionId, onFilterChange, onDismiss, onSelect, navigateRef}) => {
    const statusContext = useMemo(() => new TestIssueContext(handler, status), [handler, status]);
    const [selectionCount, setSelectedCount] = useState<number>(0);
    const [disbandableCount, setDisbandableCount] = useState<number>(0);
    const [disbandTargets, setDisbandTargets] = useState<TestIssueType[] | undefined>();
    const [state, setState] = useState<{ message?: string, type?: MessageBarType, submitting?: boolean }>({});
    const [externalAssociationFor, setExternalAssociationFor] = useState<TestIssueType | undefined>();
    const listRef = useRef<List>();
    const listBoundaryRef = useRef<HTMLDivElement | null>(null);
    const listResizeObserver = useRef<ResizeObserver | null>(null);
    const rowRefs = useRef<Map<string, HTMLElement | null>>(new Map());
    // pending scroll target: the issue we still need to bring into view
    const focusIssueRef = useRef<string | undefined>(undefined);
    // keep honoring the focus target until this time, so a post-select split-screen resize can still recover the scroll
    const focusUntilRef = useRef<number>(0);

    statusContext.setOnFilterChangeCallback(onFilterChange);
    statusContext.setOnDismissCallback(onDismiss);

    const registerRow = useCallback((key: string, el: HTMLElement | null) => {
        if (el) rowRefs.current.set(key, el);
        else rowRefs.current.delete(key);
    }, []);

    // Scroll the pending focus target into view if it isn't already. Keeps the target set until the
    // post-select settle window elapses, so a split-screen resize triggered by onSelect can still recover it.
    const applyFocusScroll = useCallback(() => {
        const key = focusIssueRef.current;
        if (!key) return;
        const boundary = listBoundaryRef.current;
        if (!boundary) return;

        const rowEl = rowRefs.current.get(key);
        if (!rowEl) {
            if (Date.now() >= focusUntilRef.current) {
                focusIssueRef.current = undefined;
                return;
            }
            // Row isn't paged in yet: use scrollToIndex to force the list to load the page containing it.
            // Once it renders, onPagesUpdated re-invokes this and we position it precisely below.
            const index = statusContext.allIssues.findIndex(i => i.key === key);
            if (index !== -1) listRef.current?.scrollToIndex(index, undefined, ScrollToMode.top);
            return;
        }

        // Row is rendered, so we can position it from live geometry rather than relying on the List's
        // page-height estimates, which go stale when the container is resized without a window resize.
        const rowRect = rowEl.getBoundingClientRect();
        const listRect = boundary.getBoundingClientRect();
        const topLimit = listRect.top + issueListHeaderHeight;

        // 1px tolerance so a row aligned exactly to the header edge still counts as visible.
        if (rowRect.top >= topLimit - 1 && rowRect.bottom <= listRect.bottom + 1) {
            focusIssueRef.current = undefined;
            return;
        }

        if (Date.now() >= focusUntilRef.current) {
            focusIssueRef.current = undefined;
            return;
        }

        const scroller = findScrollableAncestor(rowEl, boundary);
        if (scroller) {
            scroller.scrollTop += rowRect.top - topLimit;
        } else {
            rowEl.scrollIntoView({ block: 'start' });
        }
    }, [statusContext]);

    const scrollToIssue = useCallback((item: TestIssueType) => {
        focusIssueRef.current = item.key;
        focusUntilRef.current = Date.now() + 750; // settle window covering the onSelect-driven resize
        // Reschedule to append after onSelect trigger
        requestAnimationFrame(() => {
            requestAnimationFrame(() => applyFocusScroll());
        });
    }, [applyFocusScroll]);

    // Virtualized rows page in asynchronously; retry the scroll on each page load until the target is visible.
    const onPagesUpdated = useCallback((pages: IPage<TestIssueType>[]) => {
        const loaded = pages.filter(page => page.items && !page.isSpacer).flatMap(page => page.items ?? []);
        if (loaded.length === 0) return;
        applyFocusScroll();
    }, [applyFocusScroll]);

    // The list shrinks when onSelect opens the split view; re-run the scroll once the new size settles.
    const setListBoundary = useCallback((el: HTMLDivElement | null) => {
        listBoundaryRef.current = el;
        listResizeObserver.current?.disconnect();
        listResizeObserver.current = null;
        if (el && typeof ResizeObserver !== 'undefined') {
            const observer = new ResizeObserver(() => {
                if (!focusIssueRef.current) return;
                requestAnimationFrame(() => applyFocusScroll());
            });
            observer.observe(el);
            listResizeObserver.current = observer;
        }
    }, [applyFocusScroll]);

    useEffect(() => {
        testIssueHandler.query([status.test])
            .then(() => {
                const allTestIssues = testIssueHandler.getAllIssuesByTestId(status.test.id);
                statusContext.setKnownIssues(allTestIssues);
            });
    }, [status, statusContext, statusContext.phasesWithError]);

    // arm a period out, PollBase.start polls straight away
    useEffect(() => {
        const armId = setTimeout(() => statusContext.start(), testIssueRefreshTime);
        return () => { clearTimeout(armId); statusContext.dispose(); };
    }, [statusContext]);

    // hold the pulse while submitting or a dialog is open
    const listBusy = state.submitting || !!disbandTargets?.length || !!externalAssociationFor;
    useEffect(() => {
        if (!listBusy) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, listBusy]);

    useEffect(() => {
        if (!!statusContext.phases) {
            const phases = Array.from(statusContext.phasesWithError);
            const streams = [handler.stream!, ...statusContext.getAllOtherMainStreams()];
            testIssueHandler.queryLatestOutcomes(streams, phases);
        }
    }, [statusContext, statusContext.phases, statusContext.phasesWithError, handler]);

    useEffect(() => {
        if (statusContext.knownIssues !== undefined) {
            // check if there is an issue nav info and if it is, force select the issue to focus
            const issueNavInfo = userNavData.getData(issueNavInfoKey) as IssueNavInfo | undefined;
            if (!!issueNavInfo) {
                const findIssue = (key?: string) => statusContext.knownIssues!.find(i => i.key === key) ?? statusContext.unAcknowlegeIssues.find(i => i.key === key);
                // restore the rest of the selection first, the focused issue anchors it below
                selection.setChangeEvents(false);
                issueNavInfo.selectedKeys?.forEach(key => { if (!!findIssue(key)) selection.setKeySelected(key, true, false) });
                selection.setChangeEvents(true);
                const issue = findIssue(issueNavInfo.issueKey);
                if (!!issue) {
                    onSelect?.(issue, statusContext, true);
                    scrollToIssue(issue);
                    selection.setKeySelected(issueNavInfo.issueKey!, true, true);
                }
                userNavData.setData(issueNavInfoKey, undefined);
            }
        }
    }, [statusContext, statusContext.updated, onSelect, scrollToIssue]);

    statusContext.subscribeUpdate();

    const onSetFingerprintLink = useCallback(async (items: TestIssueType[]) => {
        state.message = undefined;
        state.type = undefined;

        if (items.length < 1) {
            state.message = "No issues selected";
            state.type = MessageBarType.warning;
            state.submitting = false;
            setState({ ...state });
            return;
        }

        state.submitting = true;
        setState({ ...state });
        const target = items.filter(i => i.isProxy).sort((a, b) => (a.startDate?.getTime() ?? 0) - (b.startDate?.getTime() ?? 0)).at(0) ?? items.at(0)!;
        items = items.filter(i => i !== target);

        let finalItem: TestIssueType | undefined;
        try {

            const fingerprints = new Set(target.errorFingerprints);
            const newFingerprints = new Set(items.flatMap(i => i.errorFingerprints));

            const phaseIds = new Set(target.phases?.map(p => p.phaseId));
            const newPhaseIds = new Set(items.flatMap(i => i.phases?.map(p => p.phaseId)));
            const diffPhaseIds = newPhaseIds.difference(phaseIds);

            if (items.length > 0 && newFingerprints.difference(fingerprints).size === 0 && diffPhaseIds.size === 0) {
                state.submitting = false;
                state.message = `Already part of Test Issue ${target.displayName}`;
                state.type = MessageBarType.warning;
                setState({ ...state });
                // re-evaluate un-acknowledge issues to clean stale issues
                statusContext.updateUnAcknowledgeIssues();

            } else {

                target.errorFingerprints = Array.from(fingerprints.union(newFingerprints));
                if (!target.phases) { target.phases = [] };
                if (diffPhaseIds.size > 0) {
                    const phases = items.flatMap(i => i.phases);
                    diffPhaseIds.forEach(phaseId => {
                        target.phases!.push(phases?.find(p => !!p && p.phaseId === phaseId)!);
                    });
                    target.setUpdated();
                }

                if (target.isProxy) {
                    if(await target.commit()) {
                        finalItem = target;
                    } else {
                        (target as TestIssueProxy).revert();
                    }
                } else {
                    finalItem = await statusContext.acknowledgeIssue(target as TestIssue, (_, message) => {
                        state.message = message;
                        state.type = MessageBarType.warning;
                    });
                }

                if (finalItem) {
                    await Promise.all(items.map(item => statusContext.disbandIssue(item)));
                } else {
                    state.message = `Failed to save changes to Test Issue ${target.displayName}`;
                    state.type = MessageBarType.error;
                }

                state.submitting = false;
                setState({ ...state });

            }
        } catch (reason) {
            state.submitting = false;
            state.message = String(reason);
            state.type = MessageBarType.error;
            setState({ ...state });
        }

        return finalItem;
    }, [state, statusContext]);

    const onFilterPhases = useCallback(() => {
        const fingerprints = new Set(selection.getSelection().flatMap(i => i.errorFingerprints));
        statusContext.triggerOnFilterChangeCallback(statusContext.testStatus.test.id, fingerprints.values().map(f => `!${f}`).toArray());
        statusContext.triggerOnDismissCallback();
    }, [statusContext]);

    const issues: TestIssueType[] = useMemo(() => statusContext.allIssues, [statusContext, statusContext.updated]);
    const duplicateGroups = useMemo(() => statusContext.duplicateIssueGroups, [statusContext, statusContext.updated]);

    const selection = useMemo(() => new Selection({
        onSelectionChanged: () => {
            const count = selection.getSelectedCount();
            setSelectedCount(count);
            // only acknowledged issues have a server side link to drop
            setDisbandableCount(selection.getSelection().filter(i => i.isProxy).length);
        },
        getKey: (item: TestIssueType, index?: number): string => {
            return item.key;
        }
    }), [statusContext]);

    // hand the whole selection to the next mount, the split panel merges the focused issue in
    useEffect(() => {
        return () => {
            const selectedKeys = selection.getSelection().map(i => i.key);
            if (!selectedKeys.length) return;
            const info = (userNavData.getData(issueNavInfoKey) as IssueNavInfo | undefined) ?? {};
            userNavData.setData(issueNavInfoKey, { ...info, selectedKeys: selectedKeys });
        };
    }, [selection]);

    const onDisbandIssues = useCallback(async (items: TestIssueType[]) => {
        state.message = undefined;
        state.type = undefined;

        // a new issue has no server side link to drop, the detail panel disallows it too
        const targets = items.filter(i => i.isProxy);

        if (targets.length < 1) {
            state.message = "No acknowledged issues selected";
            state.type = MessageBarType.warning;
            state.submitting = false;
            setState({ ...state });
            return;
        }

        state.submitting = true;
        setState({ ...state });

        // a rejected post resolves false rather than throwing, so check every result
        const results = await Promise.allSettled(targets.map(item => statusContext.disbandIssue(item)));
        results.forEach(result => {
            if (result.status === 'rejected') console.debug(`Failed to disband test issue: ${result.reason}`);
        });
        const failed = results.filter(result => result.status === 'rejected' || !result.value).length;

        if (failed) {
            state.message = targets.length === 1? "Failed to disband the issue"
                            : failed === targets.length? `Failed to disband all ${failed} issues`
                            : `Failed to disband ${failed} of ${targets.length} issues`;
            state.type = MessageBarType.error;
        }

        // some issues left the list, the detail panel may be showing one of them
        if (failed < targets.length) onSelect?.(undefined, statusContext, true);
        // leave the failed ones selected so a retry is one click away
        if (!failed) selection.setAllSelected(false);

        state.submitting = false;
        setState({ ...state });
    }, [state, statusContext, selection, onSelect]);

    // Select + focus a row in the list, then open it in the detail panel.
    const navigateToIssue = useCallback<NavigateToIssueFn>((issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => {
        if (!issues.length) return;
        const toggleSelection = selection.getSelection().some(item => issues.some(i => i === item));
        if (toggleSelection) {
           issues.forEach(issue => selection.setKeySelected(issue.key, false, false));
        } else {
            issues.forEach(issue => selection.setKeySelected(issue.key, true, true));
        }
        const firstIssue = toggleSelection? selection.getSelection().at(0): issues.at(0)!;
        onSelect?.(firstIssue, context ?? statusContext, force ?? true);
        !!firstIssue && scrollToIssue(firstIssue);
    }, [onSelect, statusContext, scrollToIssue, selection]);

    // expose navigate to the sibling detail panel
    useEffect(() => {
        if (!navigateRef) return;
        navigateRef.current = navigateToIssue;
        return () => { navigateRef.current = undefined; };
    }, [navigateRef, navigateToIssue]);

    const columns = useMemo(() => getColumns(statusContext, navigateToIssue), [statusContext, navigateToIssue]);

    const onRenderRow = useMemo(() => onRenderRowFactory(statusContext, (item?: TestIssueType) => {
        onSelect?.(item, statusContext);
        item && scrollToIssue(item);
    }, registerRow), [statusContext, selection, scrollToIssue, onSelect, registerRow]);

    const customClasses = getCustomClasses();

    return <>
            <Stack horizontal style={{marginLeft: 0, marginTop: 0}}>
                {externalAssociationFor && <AssociateExternalIssueModal issue={externalAssociationFor} statusContext={statusContext} useSkip onClose={() => { setExternalAssociationFor(undefined) }} />}
                {!!disbandTargets?.length &&
                    <ConfirmChangeIssueModal
                        title={disbandTargets.length > 1? `Disband ${disbandTargets.length} Issues` : 'Disband Issue'}
                        text={disbandTargets.length > 1? `Are you sure you want to disband these ${disbandTargets.length} issues?` : 'Are you sure you want to disband this issue?'}
                        textButton="Disband"
                        onClick={() => onDisbandIssues(disbandTargets)}
                        onClose={() => setDisbandTargets(undefined)}
                    />
                }
                <CommandBarButton
                    className={customClasses.actionBar}
                    styles={{ root: { padding: "10px 8px 10px 8px" } }}
                    iconProps={{ iconName: "Link" }}
                    disabled={selectionCount < 1 || state.submitting || statusContext.refreshing}
                    onClick={() => {
                        onSetFingerprintLink(selection.getSelection())
                            .then((target) => {
                                if (target) {
                                    onSelect?.(target, statusContext, true);
                                    setExternalAssociationFor(target);
                                }
                            })
                    }}
                    text={selectionCount < 1? "Link Issues": `Link ${selectionCount} Issue(s)`}
                />
                <CommandBarButton
                    className={customClasses.actionBar}
                    styles={{ root: { padding: "10px 8px 10px 8px" } }}
                    iconProps={{ iconName: "RecycleBin" }}
                    disabled={disbandableCount < 1 || state.submitting || statusContext.refreshing}
                    onClick={() => setDisbandTargets(selection.getSelection().filter(i => i.isProxy))}
                    text={disbandableCount < 1? "Disband Issues": `Disband ${disbandableCount} Issue(s)`}
                />
                {statusContext.hasOnFilterChangeCallback &&
                    <CommandBarButton
                        className={customClasses.actionBar}
                        styles={{ root: { padding: "10px 8px 10px 8px" } }}
                        iconProps={{ iconName: "Filter" }}
                        disabled={!selectionCount || state.submitting}
                        onClick={() => onFilterPhases()}
                        text="Filter Phases"
                    />
                }
                <Stack grow horizontal horizontalAlign="end" verticalAlign="center">
                    <TestIssueRefreshIndicator statusContext={statusContext} />
                </Stack>
            </Stack>
            {!!state.message &&
                <Stack style={{marginLeft: 10, marginTop: 0, maxWidth: 500}}>
                    <MessageBar messageBarType={state.type ?? MessageBarType.error} isMultiline={false}
                        onDismiss={() => setState({})}
                        > {state.message} </MessageBar>
                </Stack>
            }
            {!!duplicateGroups.length &&
                <Stack style={{marginLeft: 10, marginTop: 0, maxWidth: 700}}>
                    <MessageBar messageBarType={MessageBarType.warning} isMultiline={true}>
                        {"Acknowledged more than once: "}
                        {duplicateGroups.map((group, index) =>
                            <React.Fragment key={`dup-${group[0].key}`}>
                                {index > 0 && ", "}
                                <Link onClick={() => {
                                        // Link Issues merges the selection, so it has to be this group alone
                                        selection.setAllSelected(false);
                                        navigateToIssue(group, statusContext, true);
                                    }}>{group[0].displayName}</Link>
                            </React.Fragment>
                        )}
                        {". Use Link Issues to merge them."}
                    </MessageBar>
                </Stack>
            }
            <Stack grow style={{flex: '1 1 auto', minHeight: 0, position:'relative', marginTop: 0}}>
                { !!statusContext.knownIssues &&
                    <div ref={setListBoundary} style={{ height: '100%' }}>
                        <ScrollablePane>
                            <DetailsList
                                styles={{ root: {overflowX: 'hidden !important'}}}
                                items={issues}
                                setKey={statusContext.testStatus.test.id}
                                getKey={(item, index) => `issue-${item.key}-${index}`}
                                compact={true}
                                columns={columns}
                                isHeaderVisible={true}
                                selectionMode={SelectionMode.multiple}
                                selection={selection}
                                layoutMode={DetailsListLayoutMode.justified}
                                onRenderDetailsHeader={onRenderDetailsHeader}
                                onRenderRow={onRenderRow}
                                listProps={{
                                    componentRef: (list: List) => { listRef.current = list; },
                                    onPagesUpdated: onPagesUpdated
                                }}
                            />
                        </ScrollablePane>
                    </div>
                }
                { !statusContext.knownIssues &&
                    <Stack horizontalAlign='center' style={{ width: "100%", position: "absolute", top: 24 }} tokens={{childrenGap: 8}}>
                        <Text style={{ fontSize: 24 }}>Loading Data</Text>
                        <Spinner size={SpinnerSize.large} />
                    </Stack>
                }
            </Stack>
        </>
});

export const testIssueColor = (isUnacknowledged?: boolean) => {
    if (isUnacknowledged) {
        const theme = getHordeTheme();
        return theme.palette.magenta;
    } else {
        const statusColor = dashboard.getStatusColors();
        return statusColor.get(StatusColor.User2);
    }
}

export const issueBadgeBackground = (item: TestIssueType, phaseCount?: number) => {
    const statusColor = dashboard.getStatusColors();
    const theme = getHordeTheme();

    if (!item.isProxy) {
        // new issue
        return theme.palette.magenta;
    }
    if (phaseCount !== undefined && !phaseCount) {
        // stale issue
        return statusColor.get(StatusColor.Waiting);
    }
    // ack issue
    return statusColor.get(StatusColor.User2);
}

export const TestIssueStatus: React.FC<{ issue: TestIssueType, statusContext?: TestIssueContext }> = observer(({ issue, statusContext }) => {

    const phaseCount = useMemo(() => statusContext?.getPhaseCount(issue), [issue, issue.updated, statusContext, statusContext?.updated]);

    issue.subscribeUpdated();

    const issueDays = useMemo(() => issue.isProxy? Math.floor((Date.now() - issue.startDate.getTime()) / (1000 * 60 * 60 * 24)) : 0, [issue]);

    return <Stack style={{ padding: '2px 8px', borderRadius: 3, backgroundColor: issueBadgeBackground(issue, phaseCount), cursor: 'default', position: 'relative' }} horizontal horizontalAlign="center" verticalAlign="center">
                <Text style={{overflow: 'hidden', whiteSpace: 'nowrap', color: 'white', fontSize: 11}}>{issue.status}</Text>
                {!!issueDays &&
                    <Text style={{ fontSize: 8, position: 'absolute', color: 'white', userSelect: "none", top: -1, left: 1 }} title={`${issueDays} days since ack`}>{issueDays > maxDays? `${maxDays}+` : issueDays}</Text>
                }
            </Stack>
});

export const TestIssueDisplayNameSimple: React.FC<{ issue: TestIssueType }> = observer(({ issue }) => {

    issue.subscribeUpdated();
    const theme = getHordeTheme();

    const externalIssueUrl = issue.externalIssueKey && dashboard.externalIssueService? `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}` : undefined;

    const textNode = <Text style={{fontSize: 11, fontWeight: 800, color: theme.palette.themeLight, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: !externalIssueUrl? 'default' : 'pointer'}}>{issue.displayName}</Text>;

    return <Stack horizontal verticalAlign="center" style={{ padding: 4 }}>
                    {!externalIssueUrl && textNode }
                    {!!externalIssueUrl && <Link href={externalIssueUrl} target="_blank">{textNode}</Link>}
            </Stack>
});

export const TestIssueSummarySimple: React.FC<{ issue: TestIssueType }> = observer(({ issue }) => {

    issue.subscribeUpdated();

    return <Stack horizontal verticalAlign="center" verticalFill style={{ cursor: 'default', maxWidth: 700 }}>
                <Text style={{fontSize: 11, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap'}}>{issue.summary}</Text>
            </Stack>
});

const TestIssueDisplayName: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, isAlt?: boolean }> = observer(({ issue, statusContext, isAlt }) => {
    const [outcome, setOutcome] = useState<TestPhaseOutcome | undefined>();

    useEffect(() => {
        let cancelled = false;
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            const fingerprints = issue.errorFingerprints;
            const outcomeFound = statusContext.findFromLatestPhaseOutcomes((_, entry) => {
                return !!entry.errorFingerprint && fingerprints.some(f => f === entry.errorFingerprint)
            }, issue.phases?.map(p => p.phaseId) ?? [])?.outcome;
            setOutcome(outcomeFound ?? TestPhaseOutcome.Unknown);
            const count = statusContext.getPhaseCount(issue);
            if (!count && !!issue.phases?.length) {
                const streams = [statusContext.stream!, ...statusContext.getAllOtherMainStreams()];
                const phases = statusContext.getExpectedPhaseRefs(issue);
                // fetch none failing outcomes
                testIssueHandler.queryLatestOutcomes(streams, phases)
                    .then(() => {
                        if (cancelled) return;
                        // scan all the latest results from related phases. And look for fingerprints or skipped outcome
                        let possiblyReproduced = false;
                        let sumOutcome = TestPhaseOutcome.Unknown;
                        statusContext.walkAllLatestPhaseOutcomes((_, entry) => {
                            if (possiblyReproduced) return;
                            if (!entry.isCurrent) return;
                            if (!!entry.errorFingerprint || entry.outcome === TestPhaseOutcome.NotRun) {
                                possiblyReproduced = true;
                            } else if (entry.outcome === TestPhaseOutcome.Skipped || entry.outcome === TestPhaseOutcome.Success) {
                                sumOutcome = getPhaseOutcomeRate(entry.outcome) > getPhaseOutcomeRate(sumOutcome) ? entry.outcome : sumOutcome
                            }
                        }, phases.map(p => p.id));
                        if (!possiblyReproduced && sumOutcome !== TestPhaseOutcome.Unknown) setOutcome(sumOutcome);
                    });
            }
        }
        return () => { cancelled = true };
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated])

    issue.subscribeUpdated();

    const theme = getHordeTheme();

    const externalIssueUrl = issue.externalIssueKey && dashboard.externalIssueService? `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}` : undefined;

    const textNode = <Text style={{fontSize: isAlt? 12 : 11, fontWeight: 800, color: isAlt? theme.palette.neutralDark : theme.palette.neutralSecondaryAlt, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: !externalIssueUrl? 'default' : 'pointer'}}>{issue.displayName}</Text>;
    const iconColor = outcome? getPhaseOutcomeColor(outcome) : undefined;
    const iconName = outcome === TestPhaseOutcome.Interrupted? "IncidentTriangle" : outcome === TestPhaseOutcome.Success? "StatusCircleInner" : "TriangleShapeSolid"

    return <Stack horizontal verticalAlign="center" style={{ padding: 2 }}>
                <Stack style={{ paddingRight: 5, cursor: 'default' }} title={outcome}>
                    {!outcome && <Spinner size={SpinnerSize.xSmall} />}
                    {!!outcome && <FontIcon style={{ fontSize: 14, color: iconColor }} iconName={iconName} />}
                </Stack>
                {!externalIssueUrl && textNode }
                {!!externalIssueUrl && <Link href={externalIssueUrl} target="_blank" style={{fontSize: 11}}>{textNode}</Link>}
            </Stack>
});

const TestIssueSummary: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, fingerprints?: string[] }> = observer(({ issue, statusContext, fingerprints }) => {
    const [altMessage, setAltMessage] = useState<string | undefined>();

    useEffect(() => {
        if (statusContext.isKnownIssuesLoaded && (!issue.summary || !!fingerprints )) {
            statusContext.fetchErrorSummary(issue, fingerprints).then((message) => {
                if (issue.isProxy || !!fingerprints) {
                    setAltMessage(message);
                } else if (message) {
                    issue.summary = message;
                    issue.setUpdated();
                }
            });
        }
    }, [statusContext, statusContext.updated, issue, issue.updated, fingerprints?.join()]);

    return <Stack horizontal verticalAlign="start" style={{ cursor: 'default' }}>
                <Text style={{fontSize: 11, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap'}}>{!fingerprints? (issue.summary ?? altMessage) : (altMessage ?? issue.summary)}</Text>
            </Stack>
});

const TestIssueDetails: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onIssueChange?: (issue?: TestIssueType) => void }> = observer(({ issue, statusContext, onIssueChange }) => {
    const [externalAssociationShown, setExternalAssociationShown] = useState<boolean>(false);
    const [confirmDisbandShown, setConfirmDisbandShown] = useState<boolean>(false);
    const [confirmRemoveExternalShown, setConfirmRemoveExternalShown] = useState<boolean>(false);
    const [editingFields, setEditingFields] = useState<number>(0);
    const [pendingCommits, setPendingCommits] = useState<number>(0);
    const [saveError, setSaveError] = useState<string | undefined>();
    const [notice, setNotice] = useState<string | undefined>();

    useEffect(() => {
        if (statusContext.isKnownIssuesLoaded && !issue.isProxy && issue.summary === undefined) {
            statusContext.fetchErrorSummary(issue).then((message) => {
                if (message) {
                    issue.summary = message;
                    issue.setUpdated();
                }
            });
        }
    }, [statusContext, statusContext.updated, issue]);

    // the fields remount closed on an updated bump without reporting it
    useEffect(() => {
        setEditingFields(0);
    }, [issue, issue.updated]);

    // clamped, a close reported after the reset above would strand the count below zero and never hold again
    const onFieldEditingChange = useCallback((editing: boolean) => {
        setEditingFields(count => Math.max(0, count + (editing? 1 : -1)));
    }, []);

    // hold while the user owns the issue, onChange fires before editing off so the counts overlap
    const holdRefresh = editingFields > 0 || pendingCommits > 0
        || externalAssociationShown || confirmDisbandShown || confirmRemoveExternalShown;
    useEffect(() => {
        if (!holdRefresh) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, holdRefresh]);

    // report a rejection and keep the staged edit for a retry, commit resolves false more often than it throws
    const commitIssue = useCallback((apply: () => void, whatFailed: string) => {
        apply();
        setSaveError(undefined);
        setPendingCommits(count => count + 1);
        return issue.commit()
            .then(saved => {
                if (!saved) setSaveError(`Failed to ${whatFailed}. The change is kept locally, retry to save it.`);
            })
            .catch(reason => setSaveError(`Failed to ${whatFailed}: ${reason}. The change is kept locally, retry to save it.`))
            .finally(() => setPendingCommits(count => count - 1));
    }, [issue]);

    statusContext.subscribeUpdate();

    const theme = getHordeTheme();
    const customClasses = getCustomClasses();

    const statusList: IContextualMenuItem[] = [
        {
            key: 'ack',
            iconProps: { iconName: "IssueNew" },
            text: "Acknowledge",
            style: { height: 25 },
            onClick: () => {
                setNotice(undefined);
                setSaveError(undefined);
                statusContext.acknowledgeIssue(issue as TestIssue, (_, message) => setNotice(message))
                    .then(issue => onIssueChange?.(issue))
                    // the clash query can reject, unlike a post
                    .catch(reason => setSaveError(`Failed to acknowledge the issue: ${reason}.`))
            },
            disabled: issue.isProxy || statusContext.refreshing
        },
        {
            key: 'disband',
            iconProps: { iconName: "RecycleBin" },
            text: "Disband",
            style: { height: 25 },
            onClick: () => { setConfirmDisbandShown(true) },
            disabled: !issue.isProxy || statusContext.refreshing
        },
    ];

    const statusItems: ICommandBarItemProps[] = [
        {
            key: 'status_items',
            text: "",
            style: { height: 19 },
            iconProps: { iconName: "Pulse" },
            subMenuProps: {
                items: statusList
            }
        }
    ];

    const externalList: IContextualMenuItem[] = [];

    if (dashboard.externalIssueService) {

        if (issue.externalIssueKey) {
            externalList.push({
                key: 'external_issue_view',
                text: `View Issue`,
                iconProps: { iconName: "Share" },
                href: `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}`,
                target: "_blank",
                style: { color: "unset", height: 25 }
            });
            externalList.push({
                key: 'external_issue_remove',
                iconProps: { iconName: "Delete" },
                text: `Remove`,
                style: { height: 25 },
                onClick: () => { setConfirmRemoveExternalShown(true) }
            })
        }

        externalList.push({
            key: 'external_issue_associate',
            iconProps: { iconName: "Link" },
            text: `Associate Issue`,
            style: { height: 25 },
            onClick: () => { setExternalAssociationShown(true) }
        })

        // externalList.push({
        //     key: 'external_issue_create',
        //     text: `Create New Issue`,
        //     iconProps: { iconName: "Add" },
        //     onClick: () => {  },
        //     disabled: true
        // });

    };

    const externalItems: ICommandBarItemProps[] = [
        {
            key: 'external_items',
            text: dashboard.externalIssueService?.name ?? "???",
            style: { height: 19, fontSize: 11 },
            iconProps: { iconName: "Tag" },
            subMenuProps: {
                items: externalList
            }
        }
    ];

    return <Stack verticalFill>
            <Stack verticalAlign="start" verticalFill>
                {externalAssociationShown &&
                    <AssociateExternalIssueModal
                        issue={issue}
                        statusContext={statusContext}
                        onClose={() => { setExternalAssociationShown(false) }}
                        onAcknowledge={(issue) => onIssueChange?.(issue)}
                    />
                }
                {confirmDisbandShown &&
                    <ConfirmChangeIssueModal
                        title='Disband Issue'
                        text='Are you sure you want to disband this issue?'
                        textButton="Disband"
                        onClick={() => statusContext.disbandIssue(issue)}
                        onClose={() => setConfirmDisbandShown(false)}
                    />
                }
                {confirmRemoveExternalShown &&
                    <ConfirmChangeIssueModal
                        title={`Remove ${dashboard.externalIssueService?.name ?? "???"}`}
                        text='Are you sure you want to remove this association?'
                        textButton="Remove"
                        onClick={() => commitIssue(() => { issue.externalIssueKey = undefined }, "remove the association")}
                        onClose={() => setConfirmRemoveExternalShown(false)}
                    />
                }
                <Stack grow={0} style={{marginTop: 5, paddingBottom: 3, borderBottom: `1px solid ${theme.palette.neutralLight}`}} horizontal tokens={{childrenGap: 10}} verticalAlign="center">
                    <Stack horizontal tokens={{childrenGap: 4}}>
                        <Stack style={{width: 60}}>
                            <TestIssueStatus issue={issue} statusContext={statusContext}/>
                        </Stack>
                        <CommandBar styles={{ root: { height: 19, padding: 0, backgroundColor: "unset" } }}
                            className={customClasses.actionBarAlt}
                            items={statusItems}
                            key={`s-${issue.key}-${issue.id}`}
                            onReduceData={() => undefined} />
                    </Stack>
                    <Stack horizontal tokens={{childrenGap: 10}}>
                        <Stack style={{ height: 19 }}>
                            <TestIssueDisplayName issue={issue} statusContext={statusContext} isAlt/>
                        </Stack>
                        {!!externalItems.length &&
                            <CommandBar styles={{ root: { height: 19, padding: 0, backgroundColor: "unset" } }}
                                className={customClasses.actionBarAlt}
                                key={`s-${issue.key}-${issue.updated}`}
                                items={externalItems}
                                onReduceData={() => undefined} />
                        }
                    </Stack>
                </Stack>
                {!!notice &&
                    <MessageBar messageBarType={MessageBarType.warning} isMultiline={true} onDismiss={() => setNotice(undefined)}>
                        {notice}
                    </MessageBar>
                }
                {!!saveError &&
                    <MessageBar messageBarType={MessageBarType.error} isMultiline={false} onDismiss={() => setSaveError(undefined)}>
                        {saveError}
                    </MessageBar>
                }
                <Stack style={{ overflow: 'hidden'}} grow={1} verticalFill>
                    <EditableTextField
                        key={`s-${issue.key}-${issue.updated}`}
                        label="Summary"
                        text={issue.summary}
                        onChange={(value) => commitIssue(() => { issue.summary = value }, "save the summary")}
                        onEditingChange={onFieldEditingChange}
                        placeholder="add a summary"
                        disableMarkdown={true}
                    />
                </Stack>
            </Stack>
            <EditableTextField
                key={`n-${issue.key}-${issue.updated}`}
                label="Notes"
                text={issue.notes}
                onChange={(value) => commitIssue(() => { issue.notes = value }, "save the notes")}
                onEditingChange={onFieldEditingChange}
                placeholder="add notes"
                multiline={true}
                style={{marginLeft: 5}}
            />
        </Stack>
});

const TestIssueRelatedHint: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void }> = observer(({ issue, statusContext, onSelect }) => {
    const [related, setRelated] = useState<TestIssueProxy[]>([]);

    useEffect(() => {
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            setRelated(statusContext.getRelatedStaleIssues(issue));
        }
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, statusContext.updated, issue, issue.updated]);

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();
    issue.subscribeUpdated();

    if (!related.length) return null;

    const renderCard = () =>
        <Stack style={{ padding: '8px 12px', maxWidth: 460 }} tokens={{ childrenGap: 6 }}>
            <Text style={{ fontSize: 12, fontWeight: 600 }}>Possible related issues</Text>
            <Text style={{ fontSize: 11 }}>Issues failed for the same phases (the error fingerprint may have drifted)</Text>
            <Stack tokens={{ childrenGap: 4 }} style={{ paddingTop: 2 }}>
                { related.map(known => {
                    const expectedPhaseNames = statusContext
                        .getExpectedPhaseRefs(known)
                        .filter(phase => issue.phases?.some(p => p.phaseId === phase.id))
                        .map(phase => phase.name);
                    return  <HoverCard
                                key={`r-${known.key}`} 
                                plainCardProps={{
                                    onRenderPlainCard: (data) =>
                                        !data.summary? null : <Stack tokens={{childrenGap: 5}} style={{padding: 4, paddingRight: 10}} horizontal verticalAlign="center">
                                            <TestIssueSummarySimple issue={data}/>
                                        </Stack>,
                                    renderData: known,
                                    directionalHint: DirectionalHint.leftCenter,
                                    calloutProps: { isBeakVisible: false }
                                }}
                                type={HoverCardType.plain} cardOpenDelay={150} sticky={false} styles={{host: {width: '100%'}}}
                            >
                            <Stack horizontal verticalAlign="start" tokens={{ childrenGap: 6 }}>
                                <Stack style={{minWidth: 45, paddingLeft: 3}}><TestIssueStatus issue={known}/></Stack>
                                <Text style={{ fontSize: 11, fontWeight: 600, whiteSpace: 'nowrap', cursor: onSelect? 'pointer' : 'default' }} onClick={onSelect? (ev) => { ev.stopPropagation(); onSelect([known], statusContext) } : undefined}>{known.displayName}</Text>
                                <Stack tokens={{ childrenGap: 2 }} style={{maxWidth: 300}}>
                                    {
                                        expectedPhaseNames.slice(0, 3).map((name, idx) =>
                                            <Text key={`p=${idx}`}
                                                style={{ fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                                            >{name}</Text>
                                        )
                                    }
                                    { expectedPhaseNames.length > 3 && <Text style={{ fontSize: 11}}>(and {expectedPhaseNames.length - 3} more)...</Text> }
                                </Stack>
                            </Stack>
                        </HoverCard>
                    })
                }
            </Stack>
        </Stack>;

    return <HoverCard
                plainCardProps={{
                    onRenderPlainCard: renderCard,
                    directionalHint: DirectionalHint.topLeftEdge,
                    calloutProps: { isBeakVisible: false }
                }}
                type={HoverCardType.plain} cardOpenDelay={300} sticky={false}>
                <Link style={{ position: 'relative', cursor: onSelect? 'pointer' : 'default' }} title="Possibly related to a stale issue on the same phase"
                    onClick={onSelect? (ev) => { ev.stopPropagation(); onSelect(related, statusContext, true) } : undefined}>
                    <FontIcon iconName="Relationship" style={{ fontSize: 14, paddingLeft: 6 }} />
                    { related.length > 1 &&
                        <Text style={{ position: "absolute", left: 2, bottom: 0, fontSize: 8 }}>{related.length}</Text>
                    }
                </Link>
            </HoverCard>;
});

const TestIssueLinks: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void }> = observer(({ issue, statusContext, onSelect }) => {
    issue.subscribeUpdated();

    const phaseCount = useMemo(() => statusContext.getPhaseCount(issue), [issue, issue.updated, statusContext, statusContext?.updated]);

    return <Stack tokens={{childrenGap: 5}} horizontal>
            { statusContext.hasOnFilterChangeCallback &&
                <Link style={{position: 'relative', cursor: 'pointer'}}
                    title="Filter phases"
                    onClick={() => {
                        statusContext.triggerOnFilterChangeCallback(statusContext.testStatus.test.id, issue.errorFingerprints.map(f => `!${f}`));
                        statusContext.triggerOnDismissCallback();
                    }}
                >
                    <FontIcon
                        iconName="Filter"
                        style={{fontSize: 14, paddingLeft: 6}}
                        />
                    <Text style={{position: "absolute", right: 0, bottom: 0, fontSize: 8}}>{phaseCount}</Text>
                </Link>
            }
            { !issue.isProxy && <TestIssueRelatedHint issue={issue} statusContext={statusContext} onSelect={onSelect} /> }
            { issue.isProxy && !!issue.id &&
                <Link style={{paddingLeft: 3, paddingTop: 3}} href={`/test-automation/issue/${issue.id}`} target="_blank" title="Open issue history">
                    <FontIcon iconName="TimeEntry" style={{cursor: 'pointer', fontSize: 14}}/>
                </Link>
            }
        </Stack>
});

const onRenderStreamsCard = (props: {streams?: Set<StreamData>, project: string}): JSX.Element => {
    const {streams, project} = props;
    return <Stack style={{pointerEvents: 'none', padding: 10, maxWidth: 600}} tokens={{childrenGap: 5}}>
                {project}: {Array.from(streams?.values().map(s => s.name) ?? []).join(', ')}
            </Stack>
}

const TestIssueStreams: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext }> = observer(({ issue, statusContext }) => {
    const [streams, setStreams] = useState<MapSet<StreamData> | undefined>();

    useEffect(() => {
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            const fingerprints = issue.errorFingerprints;
            const streamSet = new MapSet<StreamData>();
            statusContext.walkAllLatestPhaseOutcomes((_, entry) => {
                if (!!entry.errorFingerprint
                    && fingerprints.some(f => f === entry.errorFingerprint)) {
                    const streamData = projectStore.streamById(entry.streamId);
                    if (!!streamData) {
                        streamSet.get(streamData.project?.name ?? "").add(streamData);
                    }
                }
            }, issue.phases?.map(p => p.phaseId) ?? []);
            setStreams(streamSet);
        }
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated])

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();

    const projects = useMemo(() => Array.from(streams?.entries().map(([key, ]) => key) ?? []).sort((a, b) => a.localeCompare(b)), [streams]);

    const DetailsCardProps = (item: {streams?: Set<StreamData>, project: string}): IPlainCardProps => ({
        onRenderPlainCard: onRenderStreamsCard,
        renderData: item,
        directionalHint: DirectionalHint.bottomLeftEdge,
        calloutProps: { isBeakVisible: false }
    });

    return <Stack tokens={{childrenGap: 2}}>
            { !testIssueHandler.queryPhaseOutcomesLoading && projects.map(p =>
                <HoverCard key={`p-${p}`}
                    plainCardProps={DetailsCardProps({streams: streams?.get(p), project: p})}
                    type={HoverCardType.plain} cardOpenDelay={300} sticky={false} styles={{host: {width: '100%'}}}>
                    <Stack style={{...issueStyles.linkTagSmall, paddingTop: 3, paddingBottom: 3, paddingLeft: 1, borderColor: statusContext.projectStreamColors.get(p)}}>
                        <Text style={{fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: 'default'}}>
                            {projects.length > 1 && !!p && `${p} `}
                                {Array.from(streams?.get(p).values().map(s => s.name) ?? []).map(s => 
                                        <span key={`s-${s}`} style={{...issueStyles.linkTagSmall, borderColor: statusContext.projectStreamColors.get(s)}}>{s}</span>
                                    )
                                }
                        </Text>
                    </Stack>
                </HoverCard>
            )}
            { testIssueHandler.queryPhaseOutcomesLoading &&
                <Spinner size={SpinnerSize.xSmall} />
            }
        </Stack>
});

const onRenderMetasCard = (metas: string[]): JSX.Element => {
    return <Stack style={{pointerEvents: 'none', padding: 10, maxWidth: 600}} tokens={{childrenGap: 5}}>
                {metas.join(', ')}
            </Stack>
}

const TestIssuePlatforms: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext }> = observer(({ issue, statusContext }) => {
    const [metas, setMetas] = useState<MetadataRef[] | undefined>();

    useEffect(() => {
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            const fingerprints = issue.errorFingerprints;
            const metaSet = new Set<MetadataRef>();
            statusContext.walkAllLatestPhaseOutcomes((chain, entry) => {
                    if (chain.meta && !!entry.errorFingerprint
                        && fingerprints.some(f => f === entry.errorFingerprint)) {
                        metaSet.add(chain.meta);
                    }
            }, issue.phases?.map(p => p.phaseId) ?? []);
            setMetas(Array.from(metaSet));
        }
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated])

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();

    const commonKeys = useMemo(() => MetadataRef.identifyCommonKeys(metas ?? []), [metas]);
    const isSamePlatform = useMemo(() => commonKeys.includes('Platform'), [metas]);
    const platformValues = useMemo(() => Array.from(new Set(metas?.map(m =>  m.getValue('Platform') || m.getValues().at(0)))), [metas]);
    const metaValues = useMemo(() => isSamePlatform? Array.from(new Set(metas?.map(m =>  m.getValuesExcept(commonKeys).at(0) || m.getValues().findLast(() => true)))): platformValues, [metas]);

    const DetailsCardProps: IPlainCardProps = ({
        onRenderPlainCard: onRenderMetasCard,
        renderData: metaValues,
        directionalHint: DirectionalHint.bottomLeftEdge,
        calloutProps: { isBeakVisible: false }
    });

    return <>
                { !testIssueHandler.queryPhaseOutcomesLoading &&
                    <HoverCard
                        plainCardProps={DetailsCardProps}
                        type={HoverCardType.plain} cardOpenDelay={300} sticky={false} styles={{host: {width: '100%'}}}>
                        <Stack style={{paddingTop: 4, paddingBottom: 4}}>
                            <Text style={{fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: 'default'}}>
                                {platformValues.join(', ')}
                            </Text>
                        </Stack>
                    </HoverCard>
                }
                { testIssueHandler.queryPhaseOutcomesLoading &&
                    <Spinner size={SpinnerSize.xSmall} />
                }
            </>
});

const horizontalScrollTrackClass = mergeStyles({
    overflowX: 'auto',
    overflowY: 'hidden',
    whiteSpace: 'nowrap',
    scrollbarWidth: 'none',
    selectors: {
        '&::-webkit-scrollbar': { display: 'none' }
    }
});

const HorizontalScrollStack: React.FC<{ minWidth?: number, children: React.ReactNode }> = ({ minWidth, children }) => {
    const scrollRef = useRef<HTMLDivElement>(null);
    const [atStart, setAtStart] = useState(true);
    const [atEnd, setAtEnd] = useState(true);
    const scrollBy = (delta: number) => scrollRef.current?.scrollBy({ left: delta, behavior: 'smooth' });

    const updateEdges = useCallback(() => {
        const el = scrollRef.current;
        if (!el) return;
        // 1px tolerance to absorb sub-pixel rounding.
        setAtStart(el.scrollLeft <= 1);
        setAtEnd(el.scrollLeft >= el.scrollWidth - el.clientWidth - 1);
    }, []);

    // Create the observer once; `children` identity changes every render, so keying the observer on it
    // would needlessly tear it down and rebuild it each render.
    useEffect(() => {
        const el = scrollRef.current;
        if (!el || typeof ResizeObserver === 'undefined') return;
        const observer = new ResizeObserver(() => updateEdges());
        observer.observe(el);
        return () => observer.disconnect();
    }, [updateEdges]);

    // Re-evaluate edges when the item count changes: content width can change without the container resizing.
    const childCount = React.Children.count(children);
    useEffect(() => {
        updateEdges();
    }, [updateEdges, childCount]);

    // The fade must end on an opaque color to be visible over the chips; the bar keeps its translucent tint.
    const edgeColor = sectionTitleEdge();
    const fadeColor = sectionTitleBackground();
    return (
        <Stack horizontal verticalAlign="center"
            style={{ position: 'relative', minWidth: minWidth, padding: 2, borderRadius: 4, marginBottom: 4, backgroundColor: fadeColor }}>
            <IconButton
                iconProps={{ iconName: 'ChevronLeft', styles: { root: { fontSize: 12 } } }}
                disabled={atStart} onClick={() => scrollBy(-200)}
                styles={{ root: { zIndex: 2, width: 20, height: 'auto', alignSelf: 'stretch', borderRadius: 10 }, rootDisabled: { backgroundColor: 'transparent' } }}
            />
            <Stack.Item grow style={{ position: 'relative', overflow: 'hidden', minWidth: 0, margin: '2px 0' }}>
                {!atStart && <div style={{ position: 'absolute', left: 0, top: 0, bottom: 0, width: 28, pointerEvents: 'none', zIndex: 1, background: `linear-gradient(to right, ${edgeColor}, transparent)` }} />}
                <div ref={scrollRef} className={horizontalScrollTrackClass} onScroll={updateEdges}>
                    <div style={{ display: 'flex', gap: 5, width: 'max-content', alignItems: 'center' }}>
                        {children}
                    </div>
                </div>
                {!atEnd && <div style={{ position: 'absolute', right: 0, top: 0, bottom: 0, width: 28, pointerEvents: 'none', zIndex: 1, background: `linear-gradient(to left, ${edgeColor}, transparent)` }} />}
            </Stack.Item>
            <IconButton
                iconProps={{ iconName: 'ChevronRight', styles: { root: { fontSize: 12 } } }}
                disabled={atEnd} onClick={() => scrollBy(200)}
                styles={{ root: { zIndex: 2, width: 20, height: 'auto', alignSelf: 'stretch', borderRadius: 10 }, rootDisabled: { backgroundColor: 'transparent' } }}
            />
        </Stack>
    );
};

// Group phase results by phase key, sort groups by key and each group by platform.
const groupAndSortPhases = (results: TestPhaseStatus[]): TestPhaseStatus[][] => {
    const byPhaseKey = results.reduce((map, phase) => {
        const key = phase.key;
        const list = map.get(key) ?? [];
        list.push(phase);
        map.set(key, list);
        return map;
    }, new Map<string, TestPhaseStatus[]>());
    return byPhaseKey.entries()
        .map(([key, list]) => ({key: key, list: list})).toArray()
        .sort((a, b) => a.key.localeCompare(b.key))
        .map(i => i.list.sort((a, b) => {
            const aKey = a.testMetadata?.getValue('Platform') ?? a.testMetadata?.getValues().findLast(() => true) ?? "";
            const bKey = b.testMetadata?.getValue('Platform') ?? b.testMetadata?.getValues().findLast(() => true) ?? "";
            return aKey.localeCompare(bKey);
        }));
};

const TestIssuePhaseResults: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onIssueSelect?: NavigateToIssueFn }> = observer(({ issue, statusContext, onIssueSelect }) => {
    const [phaseGroups, setPhaseGroups] = useState<TestPhaseStatus[][] | undefined>();
    const [missingPhases, setMissingPhases] = useState<TestPhaseRef[] | undefined>();
    const [confirmForkingShown, setConfirmForkingShown] = useState<TestPhaseStatus | undefined>(undefined);
    const [changeState, setChangeState] = useState<{submitting?: boolean, error?: string}>({});
    const [confirmUnlinkFingerprint, setConfirmUnlinkFingerprint] = useState<string | undefined>();
    const [selectedFingerprints, setSelectedFingerprints] = useState<string[]>([]);

    useEffect(() => {
        let cancelled = false;
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            statusContext.findAllPhaseStatus(issue)
                .then((results) => {
                    if (cancelled) return;
                    const groups = groupAndSortPhases(results);
                    setPhaseGroups(groups);
                    const expectedPhaseRefs = statusContext.getExpectedPhaseRefs(issue);
                    const missingPhases = expectedPhaseRefs.filter(ref => !groups?.some(g => g.at(0)?.key === ref.key));
                    setMissingPhases(missingPhases);
                    const streams = [statusContext.stream!, ...statusContext.getAllOtherMainStreams()];
                    testIssueHandler.queryLatestOutcomes(streams, missingPhases);
                });
        }
        return () => { cancelled = true; }
    }, [issue, issue.errorFingerprints.join(), issue.phases?.map(p => p.phaseId).join(), statusContext, testIssueHandler.queryPhaseOutcomesLoading]);

    useEffect(() => {
        setSelectedFingerprints(issue.errorFingerprints.slice(0));
    }, [issue.errorFingerprints.join()]);

    // hold the pulse while fork or unlink settle
    const editShown = !!confirmForkingShown || !!confirmUnlinkFingerprint || !!changeState.submitting;
    useEffect(() => {
        if (!editShown) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, editShown]);

    issue.subscribeUpdated();
    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();

    const onForkingIssue = useCallback(async (phase: TestPhaseStatus) => {
        changeState.error = undefined;
        changeState.submitting = false;

        if (!phase.test || !phase.phaseRef) {
            console.error(`Missing test or phase reference in phase ${phase.key}`);
            return;
        }

        const fingerprints = new Set(phaseGroups?.find(group => group.some(status => status === phase))?.map(status => status.errorFingerprint!));
        const phaseId = phase.phaseRef.id;

        if (!fingerprints.size) {
            console.error(`Could not find any error fingerprint for matching phase`);
            return;
        }

        const phaseRef = { testId: phase.test.id, phaseId: phase.phaseRef.id };

        if (!issue.phases
            || (issue.errorFingerprints.length === 1 && issue.phases.length < 2)) {
            console.error("`Not enough information to differentiate phase results");
            return;
        }

        const newIssue = new TestIssue(Array.from(fingerprints));
        newIssue.phases = [phaseRef];

        try {
            const message = await statusContext.fetchErrorSummary(newIssue);
            if (message) newIssue.summary = message;
        } catch(reason) {
            // not mandatory
            console.debug(`Failed to fetch error summary: ${reason}`);
        }

        changeState.submitting = true;
        setChangeState({...changeState});
        const newProxy = await statusContext.acknowledgeIssue(newIssue);
        if (!!newProxy) {
            try {
                issue.errorFingerprints = issue.errorFingerprints.filter(f =>
                    !fingerprints.has(f)
                    || phaseGroups!.some(group => group.some(status => status.phaseRef?.id !== phaseId && status.errorFingerprint === f))
                );
                issue.phases = issue.phases.filter(p => p.phaseId !== phaseId);
                if (!await issue.commit()) {
                    if (issue.isProxy) {
                        (issue as TestIssueProxy).revert();
                    }
                    await statusContext.disbandIssue(newProxy);
                    changeState.error = "Failed to commit update to source issue. Changes reverted.";
                }
            } catch(reason) {
                if (issue.isProxy) {
                    (issue as TestIssueProxy).revert();
                }
                await statusContext.disbandIssue(newProxy);
                changeState.error = String(reason);
            }
        } else {
            changeState.error = "Failed to create forked issue.";
        }
        changeState.submitting = false;
        setChangeState({...changeState});

    },[issue, phaseGroups]);

    let count = 0;

    return <Stack style={{ overflow: 'hidden' }}>
                {!!confirmForkingShown &&
                    <ConfirmChangeIssueModal
                        title={`Fork Issue for this phase`}
                        text='Are you sure you want to fork this issue for this phase?'
                        textButton="Fork"
                        onClick={() => {
                            return onForkingIssue(confirmForkingShown).then(() => { setConfirmForkingShown(undefined) });
                        }}
                        onClose={() => setConfirmForkingShown(undefined)}
                    />
                }
                {!!confirmUnlinkFingerprint &&
                    <ConfirmChangeIssueModal
                        title={`Unlink fingerprint !${confirmUnlinkFingerprint}`}
                        text='Are you sure you want to unlink this fingerprint?'
                        textButton="Unlink"
                        onClick={() => {
                            const fingerprint = confirmUnlinkFingerprint
                            issue.errorFingerprints = issue.errorFingerprints.filter(f => f !== fingerprint);
                            return issue.commit().then((saved) => {
                                if (!saved) {
                                    // kept staged for a retry
                                    changeState.error = `Failed to unlink fingerprint !${fingerprint}. The change is kept locally, retry to save it.`;
                                    setChangeState({...changeState});
                                    return;
                                }
                                if (statusContext.errorFingerprints.has(fingerprint)) {
                                    statusContext.updateUnAcknowledgeIssues()
                                }
                            });
                        }}
                        onClose={() => setConfirmUnlinkFingerprint(undefined)}
                    />
                }
                <Stack><Label>Fingerprints:</Label></Stack>
                <HorizontalScrollStack minWidth={600}>
                    {
                        issue.errorFingerprints.map(fingerprint =>
                            <TestIssueFingerprint key={`f-${fingerprint}`} issue={issue} statusContext={statusContext}
                                fingerprint={fingerprint} highlighted={selectedFingerprints.some(f => f === fingerprint)}
                                onClick={(item) => setSelectedFingerprints((current) => current.some(f => f === item) ? current.filter(f => f !== item) : current.concat([item]))}
                                onUnlink={issue.errorFingerprints.length > 1? (item) => setConfirmUnlinkFingerprint(item) : undefined}
                            />
                        )
                    }
                </HorizontalScrollStack>
                { !!changeState.error &&
                    <MessageBar
                        messageBarType={MessageBarType.error}
                        onDismiss={() => setChangeState({})}
                        isMultiline={false}> {changeState.error} </MessageBar>
                }
                { !phaseGroups &&
                    <Stack className="expanded" style={{padding: 5}} horizontalAlign="start"><Spinner size={SpinnerSize.small} /></Stack>
                }
                { !!phaseGroups && 
                    <Stack
                        style={{ margin: '0px 4px 0px 0px', padding: '8px 4px 10px 4px', overflowY: 'auto' }}
                        key={`g-${selectedFingerprints.length}`}
                        tokens={{childrenGap: 5}} className="expanded">
                        {
                            phaseGroups.map(phases => {
                                const filteredPhases = phases.filter(p => selectedFingerprints.some(f => f === p.errorFingerprint));
                                const firstPhase = filteredPhases.at(0);
                                if (!firstPhase) return null;
                                const canFork = issue.phases!.length > 1;
                                return <PhaseResultDetails
                                            key={`p-${firstPhase.key}-${phases.length}`}
                                            issue={issue}
                                            phases={filteredPhases}
                                            context={statusContext}
                                            expanded={!(count++)}
                                            onClick={(phase) => statusContext.openPhaseView(phase)}
                                            onFork={canFork? (phase) => setConfirmForkingShown(phase) : undefined}
                                        />
                            })
                        }
                        { !!missingPhases?.length &&
                            <Stack tokens={{childrenGap: 4}}>
                                <Text>Phases not reproducing the expected outcome:</Text>
                                <Stack style={{paddingLeft: 19}} tokens={{childrenGap: 5}}>
                                    { missingPhases.map(phase => <MissingPhaseDetails key={`ep-${phase.id}`} phase={phase} issue={issue} context={statusContext} onIssueSelect={onIssueSelect}/>) }
                                </Stack>
                            </Stack>
                        }
                    </Stack>
                }
            </Stack>
});

const MissingPhaseDetails: React.FC<{phase: TestPhaseRef, issue: TestIssueType, context: TestIssueContext, onIssueSelect?: NavigateToIssueFn}> = observer(({phase, issue, context, onIssueSelect}) => {
    const [worstState, setWorstState] = useState<TestPhaseOutcome>(TestPhaseOutcome.Unknown);

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();

    useEffect(() => {
        const allPhaseOutcomes: Set<TestPhaseOutcome> = new Set();
        context.walkAllLatestPhaseOutcomes((_, entry) => {
            if (entry.isCurrent) allPhaseOutcomes.add(entry.outcome);
        }, [phase.id], context.stream);
        if (allPhaseOutcomes.size > 0) {
            setWorstState(Array.from(allPhaseOutcomes).reduce(
                (prev, current) => getPhaseOutcomeRate(current) > getPhaseOutcomeRate(prev)? current : prev
            , TestPhaseOutcome.Unknown));
        }
    }, [context, phase, testIssueHandler.queryPhaseOutcomesLoading]);

    const name = phase.name;
    const iconColor = useMemo(() => getPhaseOutcomeColor(worstState), [worstState]);
    return <Stack
            style={{...issueStyles.phaseTag}}
            horizontal horizontalAlign="start" verticalAlign="center" tokens={{childrenGap: 5}}
        >
            <Stack style={{ marginRight: 2, borderRadius: 3, background: testIssueHandler.queryPhaseOutcomesLoading? undefined : iconColor }}>
                { testIssueHandler.queryPhaseOutcomesLoading && <Spinner size={SpinnerSize.xSmall} /> }
                { !testIssueHandler.queryPhaseOutcomesLoading &&
                    <FontIcon style={{ fontSize: 14, color: iconColor, cursor: 'default', userSelect: 'none' }} iconName={"SquareShapeSolid"} title={worstState}/>
                }
            </Stack>
            <Text
                style={{maxWidth: 'calc(100vw - 500px)', fontSize: 12, fontWeight: 800, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                title={name}>{name}</Text>
            <Stack grow horizontal horizontalAlign="end" verticalAlign="center">
                { (worstState === TestPhaseOutcome.Failed || worstState === TestPhaseOutcome.Interrupted) &&
                    <TestIssueRelatedHint issue={issue} statusContext={context} onSelect={onIssueSelect} />
                }
                { context.hasOnFilterChangeCallback &&
                    <Link style={{position: 'relative', cursor: 'pointer'}}
                        title="Filter phase"
                        onClick={() => {
                            context.triggerOnFilterChangeCallback(context.testStatus.test.id, [`@${name}`]);
                            context.triggerOnDismissCallback();
                        }}
                    ><FontIcon iconName="Filter" style={{fontSize: 14, paddingLeft: 6}}/></Link>
                }
            </Stack>
        </Stack>
})

const StreamPhaseSelector: React.FC<{streamId?: string, selected: TestPhaseStatus, phases: TestPhaseStatus[], isSelectedStream?: boolean, context: TestIssueContext, onSelectPhase?: (phase: TestPhaseStatus) => void }> = observer(({streamId, selected, phases, isSelectedStream, context, onSelectPhase}) => {
    const commonKeys = useMemo(() => MetadataRef.identifyCommonKeys(phases.map(p => p.testMetadata).filter(m => !!m)), [phases]);
    const isSamePlatform = useMemo(() => !!commonKeys?.includes('Platform'), [commonKeys]);
    const byStreamId = useMemo(() => phases.reduce((map, phase) => {
        const streamId = phase.testSession?.streamId;
        if (!streamId) return map;
        const list = map.get(streamId) ?? [];
        list.push(phase);
        map.set(streamId, list);
        return map;
    }, new Map<string, TestPhaseStatus[]>()), [phases]);

    const theme = getHordeTheme();
    const streamName = projectStore.streamById(streamId)?.name ?? streamId;

    if (!streamId) {
        return (context.queryLoading || context.subQueryLoading)
            ? <Stack horizontal verticalAlign="center" style={{paddingLeft: 10}} tokens={{childrenGap: 8}}><Spinner size={SpinnerSize.small} /></Stack>
            : null;
    }

    return <Stack horizontal verticalAlign="center" style={isSelectedStream? issueStyles.selectGutter : {paddingLeft: 10}} tokens={{childrenGap: 8}}>
            <Stack style={{...issueStyles.linkTagSmall, marginTop: 2, marginBottom: 2, paddingTop: 1, paddingBottom: 1, borderColor: context.projectStreamColors.get(projectStore.streamById(streamId)?.project?.name ?? "")}}>
                <Text style={{fontSize: 12, userSelect: 'none', color: isSelectedStream? theme.palette.neutralDark : theme.palette.neutralSecondary}}>
                    {projectStore.projectByStreamId(streamId)?.name ?? ""}
                    {<span style={{...issueStyles.linkTagSmall, marginLeft: 6, padding: 0, paddingLeft: 3, paddingRight: 3, fontSize:11, whiteSpace: 'nowrap', borderColor: context.projectStreamColors.get(streamName)}}>{streamName}</span>}
                </Text>
            </Stack>
            {
                (byStreamId.get(streamId) ?? []).map((phase, index) => {
                    const isSelected = selected === phase;
                    const color = isSelected? "#035ca1" : (dashboard.darktheme? "#6d6d6d":"#cfcfcf");
                    const meta = phase.testMetadata!;
                    const metaValues = meta.getValuesExcept(commonKeys);
                    const metaValue = !isSamePlatform ?
                            [meta.getValue('Platform'), metaValues.at(-1) !== meta.getValue('Platform')? metaValues.at(-1) : undefined].filter(m => !!m).join(' / ')
                            : metaValues.at(0) || meta.getValues().at(-1);
                    return <Stack key={`m-${index}-${phase.testMetadata!.id}`}
                            onClick={() => onSelectPhase?.(phase)}
                            title={metaValues.join(' / ')}
                            styles={{root: !isSelected? { selectors: { ':hover': { filter: dashboard.darktheme? 'brightness(1.8)' : 'brightness(0.3)' } } } : {}}}
                            style={{...issueStyles.linkTagSmallBottom, cursor: 'pointer', borderLeftColor: color, backgroundColor: isSelected? color: issueStyles.linkTagSmall.backgroundColor}}
                            ><Text style={{whiteSpace: 'nowrap', fontSize: 12, color: isSelected? 'white' : theme.palette.neutralSecondary}}>{metaValue}</Text></Stack>
                })
            }
        </Stack>
})

const PhaseResultDetails: React.FC<{ phases: TestPhaseStatus[], issue: TestIssueType, context: TestIssueContext, expanded?: boolean, onClick?: (phase: TestPhaseStatus) => void, onFork?: (phase: TestPhaseStatus) => void }> = observer(({phases, issue, context, expanded, onClick, onFork}) => {
    const [eventExpanded, setEventExpanded] = useState<boolean>(!!expanded);
    const [selectedMeta, setSelectedMeta] = useState<TestPhaseStatus>(phases.find(p => p.testSession? p.testSession.streamId === context.stream : true) ?? phases.at(0)!);

    // Re-pick once a query/subquery settles, since phases' streamId may only resolve after loading.
    useEffect(() => {
        // defer it to let other dependencies to have a change to be updated
        requestAnimationFrame(() => {
            setSelectedMeta(phases.find(p => p.testSession? p.testSession.streamId === context.stream : true) ?? phases.at(0)!);
        });
    }, [context.queryLoading, context.subQueryLoading]);

    const jobContext : JobContext | undefined = !!selectedMeta.testSession? {
        job: { id: selectedMeta.testSession.jobId, streamId: selectedMeta.testSession.streamId, change: selectedMeta.testSession.commitOrder },
        step: { id: selectedMeta.testSession.stepId! }
    } : undefined;

    const metas = useMemo(() => phases.map(p => p.testMetadata!), [phases]);
    const metaValues = useMemo(() => Array.from(new Set(metas.map(m =>  m.getValue('Platform') || m.getValues().at(0)))), [metas]);
    const fingerprints = useMemo(() => Array.from(new Set(phases.map(p => p.errorFingerprint!))), [phases]);
    // Sorted so streams of the same project are contiguous (project name, then stream name).
    const streams = (Array.from(new Set(phases.map(p => p.testSession?.streamId))).filter(s => !!s) as string[])
        .sort((a, b) =>
            (projectStore.projectByStreamId(a)?.name ?? "").localeCompare(projectStore.projectByStreamId(b)?.name ?? "")
            || (projectStore.streamById(a)?.name ?? a).localeCompare(projectStore.streamById(b)?.name ?? b));
    // Grouped by project (relies on `streams` already being sorted by project) for the phase header tags.
    const streamsByProject = Array.from(streams.reduce((map, streamId) => {
        const projectName = projectStore.projectByStreamId(streamId)?.name ?? "";
        const list = map.get(projectName) ?? [];
        list.push(streamId);
        map.set(projectName, list);
        return map;
    }, new Map<string, string[]>()));
    const customClasses = getCustomClasses();
    const theme = getHordeTheme();
    const iconColor = getPhaseOutcomeColor(selectedMeta.outcome);
    const plainCardProps: IPlainCardProps = { onRenderPlainCard: () => streams.length > 1? (
            <Stack tokens={{childrenGap: 5}} style={{padding: 13}}>
                {streams.map(stream => (
                    <StreamPhaseSelector key={`s-${stream}`} streamId={stream} selected={selectedMeta} phases={phases} isSelectedStream={selectedMeta.testSession?.streamId === stream} context={context} onSelectPhase={(phase) => setSelectedMeta(phase)}/>
                ))}
            </Stack>
        ) : null };

    return <Stack>
            <Stack
                style={{...issueStyles.phaseTag, cursor: 'pointer'}}
                horizontal horizontalAlign="start" verticalAlign="center" tokens={{childrenGap: 5}}
                onClick={() => setEventExpanded(!eventExpanded)}>
                <Stack style={{ paddingRight: 2 }}>
                    <FontIcon style={{ fontSize: 12 }} iconName={eventExpanded ? "ChevronDown" : "ChevronRight"} />
                </Stack>
                <Stack style={{ marginRight: 2, borderRadius: 3, background: iconColor }} title={`${selectedMeta.outcome} [${fingerprints.map(f => `!${f.slice(0, 2)}`).join(', ')}]`}>
                    <FontIcon style={{ fontSize: 14, color: iconColor }} iconName={"SquareShapeSolid"} />
                </Stack>
                <Text
                    style={{maxWidth: 'calc(100vw - 500px)', cursor: 'text', fontSize: 12, fontWeight: 800, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                    title={selectedMeta.name} onClick={(ev) => ev.stopPropagation()}>{selectedMeta.name}</Text>
                    <Stack horizontal grow horizontalAlign="end" style={{ overflow: 'hidden' }} tokens={{childrenGap: 3}}>
                        {streams.length > 0 &&
                            streamsByProject.map(([projectName, projectStreams]) => (
                                <Stack key={`p-${projectName}`} className={mergeStyles(issueStyles.linkTagSmall)}
                                        style={{padding: '2px 1px', borderColor: context.projectStreamColors.get(projectName)}}>
                                            <span style={{fontSize: 11, whiteSpace: 'nowrap'}} className="text">
                                                <span>{projectName}&nbsp;</span>
                                                {projectStreams.map(streamId => {
                                                    const streamName = projectStore.streamById(streamId)?.name ?? streamId;
                                                    return <span key={`s-${streamId}`} style={{...issueStyles.linkTagSmall, padding: '1px 2px', marginLeft: 2, borderColor: context.projectStreamColors.get(streamName)}}>
                                                        {streamName}
                                                    </span>
                                                })}
                                            </span>
                                    </Stack>
                            ))
                        }
                        {!!metaValues &&
                            <Text style={{ userSelect: 'none', textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 200 }}
                                title={metaValues.join(', ')}>{metaValues.join(', ')}</Text>
                        }
                    </Stack>
            </Stack>
            {eventExpanded && 
                <Stack style={{paddingTop: 5, paddingLeft: 10, paddingRight: 10}}>
                    <Stack horizontal tokens={{childrenGap:6}} style={{margin: '1px 0px'}} className={mergeStyles(issueStyles.metaTag)}>
                        <StreamPhaseSelector streamId={selectedMeta.testSession?.streamId} selected={selectedMeta} phases={phases} context={context} onSelectPhase={(phase) => setSelectedMeta(phase)}/>
                        {streams.length > 1 && 
                            <HoverCard plainCardProps={plainCardProps} type={HoverCardType.plain} cardOpenDelay={100} instantOpenOnClick sticky>
                                <FontIcon iconName="BranchMerge" style={{...issueStyles.mergeTag, cursor: 'pointer', userSelect: 'none', fontSize: 13, padding: 4}}/>
                            </HoverCard>
                        }
                    </Stack>
                    <Stack style={{maxHeight: 300, marginLeft: 8, marginTop: 10}}>
                        <Stack horizontal tokens={{childrenGap: 6}}>
                            <Stack horizontal tokens={{childrenGap: 8}} verticalFill verticalAlign="center" disableShrink>
                                <ChangeButton job={jobContext?.job} />
                                {!!jobContext &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "Assign" }}
                                        onClick={() => { open(`/job/${jobContext.job?.id}?step=${jobContext.step?.id}`, "_blank") }}
                                        text="View Job"
                                    />
                                }
                                {!!onClick &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "Timeline" }}
                                        onClick={() => { onClick(selectedMeta) }}
                                        text="History"
                                    />
                                }
                                {!!onFork &&
                                    <CommandBarButton
                                        className={customClasses.actionBar}
                                        styles={{ root: { padding: "2px 6px 2px 6px" } }}
                                        iconProps={{ iconName: "BranchFork" }}
                                        onClick={() => { onFork(selectedMeta) }}
                                        text="Fork Issue"
                                    />
                                }
                                <Stack style={{...issueStyles.linkTagSmall}} title="Fingerprint">
                                    <Text style={{fontSize: 9, fontWeight: 600, color: theme.palette.neutralTertiary, cursor: 'default', whiteSpace: 'nowrap', paddingTop: 1}}>!{selectedMeta.errorFingerprint!}</Text>
                                </Stack>
                            </Stack>
                            <Stack horizontal horizontalAlign="end" tokens={{childrenGap: 6}} style={{overflow: 'hidden'}} grow>
                            </Stack>
                        </Stack>
                        <PhaseEventsPane phase={selectedMeta} onEventsLoaded={() => { }}/>
                    </Stack>
                </Stack>
            }
        </Stack>
});

const TestIssueFingerprint: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, fingerprint: string, highlighted?: boolean, onClick?: (string) => void, onUnlink?: (string) => void }> = ({ issue, statusContext, fingerprint, highlighted, onClick, onUnlink }) => {
    const countOccurrences = useMemo(() => statusContext.errorFingerprints.has(fingerprint)
        && statusContext.errorFingerprints.get(fingerprint).values()
            .filter(pid => issue.matchPhase(pid)).toArray().length, [statusContext, fingerprint, issue]);

    return <Stack className={`${mergeStyles(issueStyles.linkTag)} ${highlighted? 'highlighted':''}`}>
                <HoverCard                                
                    plainCardProps={!!countOccurrences? {
                        onRenderPlainCard: () => <Stack style={{padding: '7px 10px', maxWidth: 500}}>
                                <TestIssueSummary issue={issue} statusContext={statusContext} fingerprints={[fingerprint]}/>
                            </Stack>,
                        directionalHint: DirectionalHint.topLeftEdge,
                        calloutProps: { isBeakVisible: false }
                    }: {onRenderPlainCard:() => null}}
                    type={HoverCardType.plain} cardOpenDelay={800} sticky={false} styles={{host: {width: '100%'}}}>
                    <Text style={{cursor: 'pointer', whiteSpace: 'nowrap', userSelect: 'none', fontSize: 11}} onClick={() => onClick?.(fingerprint)}>
                        !{fingerprint}
                        { !!countOccurrences &&
                            <Link style={{position: 'relative', cursor: 'pointer', userSelect: 'none'}} title="Filter phases">
                                <FontIcon
                                    iconName="Filter"
                                    style={{fontSize: 13, paddingLeft: 6}}
                                    />
                                <Text style={{position: "absolute", right: 0, bottom: 0, fontSize: 8}}>{countOccurrences}</Text>
                            </Link>
                        }
                        { !countOccurrences &&
                            <FontIcon
                                iconName="SearchIssue"
                                style={{cursor: 'default', color: getStatusColors().get(StatusColor.Warnings), fontSize: 12, paddingLeft: 6, userSelect: 'none'}}
                                title="not reproduced in current test"
                                />
                        }
                        { !!onUnlink &&
                            <FontIcon
                                iconName="Cancel"
                                style={{cursor: 'pointer', fontSize: 10, paddingLeft: 6, userSelect: 'none'}}
                                title="Unlink"
                                onClick={(ev) => { onUnlink(fingerprint); ev.stopPropagation() }}/>
                        }
                    </Text>
                </HoverCard>
            </Stack>
}

const ConfirmChangeIssueModal: React.FC<{ title: string, text: string, textButton: string, onClick: () => Promise<unknown>, onClose: () => void }> = ({ title, text, textButton, onClick, onClose }) => {
    const [state, setState] = useState({ submitting: false });

    return  <Dialog
                hidden={false}
                maxWidth={700}
                dialogContentProps={{
                    type: DialogType.normal,
                    title: title,
                    closeButtonAriaLabel: 'Close',
                    subText: text,
                }}
                modalProps={{ isBlocking: state.submitting }}
                onDismiss={() => onClose()}
            >
                <DialogFooter>
                    <PrimaryButton onClick={() => {
                        setState({submitting: true});
                        onClick().then(() => onClose())
                    }} text={textButton} disabled={state.submitting} />
                    <DefaultButton onClick={() => onClose()} text="Cancel" disabled={state.submitting}/>
                </DialogFooter>
            </Dialog>

}

const AssociateExternalIssueModal: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onClose: () => void, onAcknowledge?: (issue: TestIssueProxy) => void, useSkip?: boolean }> = ({ issue, statusContext, onClose, onAcknowledge, useSkip }) => {

    const [state, setState] = useState<{ error?: string, issueKey?: string, submitting?: boolean }>({ issueKey: issue.externalIssueKey });
    const { hordeClasses } = getHordeStyling();

    const externalIssueProvider = dashboard.externalIssueService?.name;

    const headerText = `${externalIssueProvider}: Associate Issue`;

    const close = () => {
        onClose();
    };

    const onSetExternalAssociation = async (remove?: boolean) => {

        state.submitting = true;
        setState({ ...state });

        try {

            let issueKey = state.issueKey?.trim();

            if (state.issueKey && state.issueKey.toLowerCase().startsWith("http")) {
                issueKey = "";
                try {
                const url = new URL(state.issueKey);
                if (url.pathname) {
                    const path = url.pathname.split("/");
                    if (path.length > 1) {
                        issueKey = path[path.length - 1];
                    }
                }
                } catch {
                    issueKey = "";
                }
            }

            // catch invalid issue key, tracking https://jira.it.epicgames.com/browse/UE-153911 for server side validation
            if (issueKey) {
                const issueKeyRegex = /^[A-Z]{2,}-\d+$/;
                if (!issueKey.match(issueKeyRegex)) {
                state.submitting = false;
                state.error = `Please provide a valid ${externalIssueProvider} issue key, for example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`;
                setState({ ...state });
                return;
                }
            }


            if (!remove && !issueKey) {
                state.submitting = false;
                state.error = `Please provide a valid ${externalIssueProvider} issue key, for example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`;
                setState({ ...state });

            } else {

                issue.externalIssueKey = remove ? undefined : issueKey

                // stay submitting until accepted, a rejection keeps the staged key
                if (issue.isProxy) {
                    if (!await issue.commit()) {
                        state.submitting = false;
                        state.error = `Failed to ${remove? "remove" : "save"} the association. The change is kept locally, retry to save it.`;
                        setState({ ...state });
                        return;
                    }
                } else {
                    let clash: string | undefined;
                    const newIssue = await statusContext.acknowledgeIssue(issue as TestIssue, (_, message) => { clash = message });
                    if (!newIssue) {
                        state.submitting = false;
                        state.error = "Failed to acknowledge the issue. The change is kept locally, retry to save it.";
                        setState({ ...state });
                        return;
                    }
                    if (!!clash) {
                        // their key may have been kept, so stay open on the message instead of reporting a save.
                        // onAcknowledge would remount the panel and take this modal with it, losing the message
                        state.submitting = false;
                        state.error = clash;
                        setState({ ...state });
                        return;
                    }
                    onAcknowledge?.(newIssue);
                }

                state.submitting = false;
                state.error = "";
                setState({ ...state });
                close();

            }
        } catch (reason) {

            state.submitting = false;
            state.error = String(reason);
            setState({ ...state });
        }

    }

    const height = state.error ? 250 : 210;

    return <Modal className={hordeClasses.modal} isOpen={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 540, height: height, minHeight: height, hasBeenOpened: false, top: "24px", position: "absolute" } }} onDismiss={() => { close() }}>
            <Stack horizontal styles={{ root: { padding: 8 } }}>
                <Stack.Item grow={2}>
                    <Text variant="mediumPlus">{headerText}</Text>
                </Stack.Item>
                <Stack.Item grow={0}>
                    <IconButton
                        iconProps={{ iconName: 'Cancel' }}
                        ariaLabel="Close popup modal"
                        onClick={() => { close(); }}
                    />
                </Stack.Item>
            </Stack>

            {!!state.error &&
                <MessageBar
                    messageBarType={MessageBarType.error}
                    onDismiss={() => setState({...state, error: undefined})}
                    isMultiline={false}> {state.error} </MessageBar>
            }


            <Stack styles={{ root: { paddingLeft: 8, width: 500, paddingTop: 12 } }}>
                <TextField label={`${externalIssueProvider} Issue Key`} placeholder={`Example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`} autoComplete="off"
                    value={state.issueKey ?? ""}
                    onChange={(ev, newValue) => {
                        ev.preventDefault();
                        setState({ ...state, issueKey: newValue?.trim() ?? "" })
                    }} />
            </Stack>

            <Stack tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 24, paddingLeft: 8, paddingBottom: 8 } }}>
                <Stack horizontal>
                    <Stack>
                        {!!issue.externalIssueKey && <DefaultButton text="Remove" disabled={state.submitting} onClick={() => { onSetExternalAssociation(true); }} />}
                    </Stack>
                    <Stack grow />
                    <Stack>
                        <Stack horizontal tokens={{ childrenGap: 12 }} style={{ paddingRight: 24 }}>
                            <PrimaryButton text="Associate" disabled={state.submitting ?? false} onClick={() => { onSetExternalAssociation(); }} />
                            <DefaultButton text={useSkip? "Skip":"Cancel"} disabled={state.submitting} onClick={() => { close(); }} />
                        </Stack>
                    </Stack>
                </Stack>
            </Stack>
        </Modal>
}

const getColumns = (status: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void) => {

    const columns: IColumn[] = [
        {
            key: 'status',
            name: 'Status',
            minWidth: 60,
            maxWidth: 60,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <Stack style={{paddingTop: 1}}><TestIssueStatus issue={issue} statusContext={status}/></Stack>
        },
        {
            key: 'issueKey',
            name: 'Issues',
            minWidth: 80,
            maxWidth: 100,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueDisplayName issue={issue} statusContext={status}/>
        },
        {
            key: 'details',
            name: 'Details',
            minWidth: 415,
            isResizable: true,
            isSorted: false,
            onRender: (issue: TestIssueType) => <Stack style={{paddingTop: 1}}><TestIssueSummary issue={issue} statusContext={status}/></Stack>
        },
        {
            key: 'links',
            name: '',
            minWidth: 40,
            maxWidth: 60,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueLinks issue={issue} statusContext={status} onSelect={onSelect}/>
        },
        {
            key: 'streams',
            name: 'Streams',
            minWidth: 90,
            maxWidth: 200,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueStreams issue={issue} statusContext={status}/>
        },
        {
            key: 'platforms',
            name: 'Platforms',
            minWidth: 90,
            maxWidth: 200,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssuePlatforms issue={issue} statusContext={status}/>
        },
    ];

    return columns;
}

const TestIssueDetailsPanel: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onDismiss?: () => void, onIssueChange?: (issue?: TestIssueType) => void, onIssueSelect?: NavigateToIssueFn }> = observer(({ issue, statusContext, onDismiss, onIssueChange, onIssueSelect }) => {
    const theme = getHordeTheme();
    const borderColor = theme.palette.neutralDark;

    useEffect(() => {
        if(issue.isProxy && !issue.id) {
            // invalid issue, probably disbanded issue
            onDismiss?.();
        }
    }, [issue, issue.updated, onDismiss]);

    return <Stack tokens={{childrenGap: 2}} style={{backgroundColor: dashboard.darktheme ? "#0000002d" : "#00000012", height: '100%', borderRadius: 5, borderTop: `2px solid ${borderColor}`}}>
                <Stack horizontal style={{backgroundColor: dashboard.darktheme? "#ffffff1b" : "#0000002d", padding: 4}}>
                    <Stack grow={1}><TestIssueDetails key={`d-${issue.key}`} issue={issue} statusContext={statusContext} onIssueChange={onIssueChange} /></Stack>
                    <Stack grow={0}>
                        <FontIcon
                            iconName="Cancel"
                            style={{cursor: 'pointer', fontSize: 12, paddingTop: 5}}
                            title="Close"
                            onClick={onDismiss}/>
                    </Stack>
                </Stack>
                <Stack style={{overflow: 'hidden', padding: 4}}>
                    <TestIssuePhaseResults issue={issue} statusContext={statusContext} onIssueSelect={onIssueSelect} key={`i=${issue.key}`}/>
                </Stack>
            </Stack>
});

export const TestIssuesSplitPanel: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, onDismiss?: () => void, onFilterChange?: (testId: string, filters: string[]) => void }> = ({ handler, status, sessionId, onDismiss, onFilterChange }) => {
    const [selectedState, setSelectedState] = useState<{issue?: TestIssueType, context?: TestIssueContext}>({});
    const selectedStateRef = useRef(selectedState);
    // navigate exposed by the list view, used by the detail panel to select/open a related issue
    const navigateRef = useRef<NavigateToIssueFn>();

    // keep ref in sync with latest state
    useEffect(() => {
        selectedStateRef.current = selectedState;
    }, [selectedState]);

    useEffect(() => {
        // on unmount
        return () => {
            if (selectedStateRef.current.issue) {
                // save the selected issue to focus when the component is mounted again
                const info = (userNavData.getData(issueNavInfoKey) as IssueNavInfo | undefined) ?? {};
                userNavData.setData(issueNavInfoKey, { ...info, issueKey: selectedStateRef.current.issue.key });
            }
        }
    }, []);

    return <Stack grow style={{height: '100%', minHeight: 0}}>
                <Stack grow style={{minHeight: 0}}>
                    <TestIssuesView status={status} sessionId={sessionId} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss}
                        navigateRef={navigateRef}
                        onSelect={(issue?: TestIssueType, context?: TestIssueContext, force?: boolean) => {
                            setSelectedState((current) => {
                                if (!force && current.issue === issue) return {};
                                if (issue && !context) console.error("Test Issue Context was not specified!");
                                return {issue: issue, context: context ?? current.context};
                            });
                        }}/>
                </Stack>
                <Stack style={!!selectedState.issue ? { height: '60%', marginTop: 6 } : undefined}>
                    { !!selectedState.issue && !!selectedState.context &&
                        <TestIssueDetailsPanel issue={selectedState.issue} statusContext={selectedState.context}
                            onDismiss={() => setSelectedState({})}
                            onIssueChange={(issue) => setSelectedState({ issue: issue, context: selectedState.context })}
                            onIssueSelect={(issues, context, force) => navigateRef.current?.(issues, context, force)}
                        />
                    }
                </Stack>
            </Stack>
}

export const TestIssuesModal: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, sessionId?: string, onDismiss: () => void, onFilterChange: (testId: string, filters: string[]) => void }> = ({ handler, status, sessionId, onDismiss, onFilterChange }) => {
    const title = status.test.name;
    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 4, width: 'calc(100vw - 300px)', hasBeenOpened: false, top: "80px" } }} onDismiss={() => onDismiss()} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Test Issues - {title}</Text></Stack>
                    <Stack grow />
                    <Stack className="Close">
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={onDismiss}
                        />
                    </Stack>
                </Stack>
                <Stack tokens={{ childrenGap: 1 }} style={{ padding: '4px 8px', overflow: "auto", height: 'calc(100vh - 150px)'} }>
                    <TestIssuesSplitPanel status={status} sessionId={sessionId} handler={handler} onFilterChange={onFilterChange} onDismiss={onDismiss}/> 
                </Stack>
            </Stack>
        </Modal>
}
