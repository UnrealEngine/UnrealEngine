// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
import { useParams } from "react-router-dom";
import { useEffect, useMemo, useState } from "react";
import { ActionButton, IconButton, Stack, Text } from "@fluentui/react";
import { AuditLine, AuditLogPanel, ItemAuditLogConfig } from "horde/components/AuditLog";
import { TopNav } from "horde/components/TopNav";
import { getHordeStyling } from "horde/styles/Styles";
import { getTestIssueLogHistory } from "./api";
import { TestIssueProxy, testIssueHandler } from "./testIssue";
import { TestPhaseOutcome } from "./api";
import { MetadataRef, TestPhaseRef, testNameHandler } from "./testData";
import { getProjectSeedStreams, PhaseInfo, TestIssueDetailsCompact } from "./testAutomationIssueDetails";

class TestIssueAuditLogLine extends AuditLine {

}

export const TestIssueLogView: React.FC = () => {

   const { issueId } = useParams<{ issueId: string }>();

   const { hordeClasses, modeColors } = getHordeStyling();

   const [issue, setIssue] = useState<TestIssueProxy | undefined>();
   const [testNames, setTestNames] = useState<Map<string, string>>(new Map());
   const [phases, setPhases] = useState<Map<string, PhaseInfo>>(new Map());
   const [streamsResolved, setStreamsResolved] = useState(false);
   const [showDetailsPanel, setShowDetailsPanel] = useState(true);

   // reopen for a freshly loaded issue, matching the Build Health Issue Tracker's panel
   useEffect(() => {
      setShowDetailsPanel(true);
   }, [issueId]);

   useEffect(() => {
      if (!issueId) {
         return;
      }

      let cancelled = false;

      // drop the previous issue's data immediately, else its title/summary briefly show under the new id
      setIssue(undefined);
      setTestNames(new Map());
      setPhases(new Map());
      setStreamsResolved(false);

      // a test issue is known and editable by definition once fetched, via TestIssueHandler
      testIssueHandler.queryTestIssue(issueId).then(async (proxy) => {
         if (cancelled) return;
         if (!proxy) {
            console.error(`Test issue ${issueId} not found`);
            return;
         }

         setIssue(proxy);

         const testIds = Array.from(new Set(proxy.phases?.map(p => p.testId) ?? []));

         if (testIds.length) {
            testNameHandler.queryTestNames(testIds).then((names) => {
               if (cancelled) return;
               setTestNames(new Map(Array.from(names.values()).map(ref => [ref.id, ref.name])));
            }).catch((reason) => console.error(`Failed to fetch test names: ${reason}`));
         }

         const phaseRefs: TestPhaseRef[] = [];

         try {
            const testPhases = await testNameHandler.queryTestPhaseNames(testIds);
            proxy.phases?.forEach(p => {
               const phase = testPhases.get(p.testId)?.find(ref => ref.id === p.phaseId);
               if (phase) {
                  phaseRefs.push(phase);
               }
            });
         } catch (reason) {
            console.error(`Failed to resolve test phases for issue ${issueId}: ${reason}`);
         }

         if (cancelled) return;

         // seed with just the phase identity, resolution fields fill in once outcomes come back
         setPhases(new Map(phaseRefs.map(p => [p.id, { ref: p, streams: new Set<string>(), outcome: TestPhaseOutcome.Unknown, metas: new Set<MetadataRef>() }])));

         if (!phaseRefs.length) {
            setStreamsResolved(true);
            return;
         }

         // resolve the reproducing stream by matching latest phase outcomes against our fingerprints
         const fingerprints = new Set(proxy.errorFingerprints);

         await testIssueHandler.queryLatestOutcomes(getProjectSeedStreams(), phaseRefs);

         if (cancelled) return;

         const outcomes = testIssueHandler.getAllLatestPhaseOutcomes(phaseRefs.map(p => p.id));
         const resolvedStreams = new Map<string, Set<string>>();
         const resolvedSessions = new Map<string, string>();
         const resolvedOutcomes = new Map<string, TestPhaseOutcome>();
         const resolvedMetas = new Map<string, Set<MetadataRef>>();
         // a phase can reproduce on several streams at once (one per metadata combo), so collect them all
         outcomes.forEach((chains, phaseId) => {
            chains.forEach(chain => chain.chain.forEach(entry => {
               if (!entry.errorFingerprint || !fingerprints.has(entry.errorFingerprint)) {
                  return;
               }
               const streams = resolvedStreams.get(phaseId) ?? new Set<string>();
               streams.add(entry.streamId);
               resolvedStreams.set(phaseId, streams);
               if (chain.meta) {
                  const metas = resolvedMetas.get(phaseId) ?? new Set<MetadataRef>();
                  metas.add(chain.meta);
                  resolvedMetas.set(phaseId, metas);
               }
               // just need one reproducing session/outcome to link and color by, first match wins
               if (!resolvedOutcomes.has(phaseId)) {
                  resolvedOutcomes.set(phaseId, entry.outcome);
                  if (entry.testDataId) {
                     resolvedSessions.set(phaseId, entry.testDataId);
                  }
               }
            }));
         });
         setPhases(new Map(phaseRefs.map(p => [p.id, {
            ref: p,
            streams: resolvedStreams.get(p.id) ?? new Set<string>(),
            sessionId: resolvedSessions.get(p.id),
            outcome: resolvedOutcomes.get(p.id) ?? TestPhaseOutcome.Unknown,
            metas: resolvedMetas.get(p.id) ?? new Set<MetadataRef>()
         }])));
         setStreamsResolved(true);

      }).catch((reason) => {
         console.error(`Failed to fetch test issue ${issueId}: ${reason}`);
         if (!cancelled) setStreamsResolved(true);
      });

      return () => { cancelled = true; };
   }, [issueId]);

   const itemAudit: ItemAuditLogConfig | undefined = useMemo(() => !issueId ? undefined : {
      id: issueId!,
      lineFactory: (entry, search) => new TestIssueAuditLogLine(entry, search),
      getHistory: (issueId, minTime, maxTime) => getTestIssueLogHistory(issueId, minTime?.toISOString(), maxTime?.toISOString(), 0, 8192 * 2),
      breadCrumbs: [
         {text: `Test Health`},
         {text: `Test Issue Log - ${issue?.displayName ?? issueId}`}
      ]
   }, [issueId, issue]);

   return <Stack className={hordeClasses.horde}>
            <TopNav />
            <Stack>
               {!!itemAudit && <AuditLogPanel itemAudit={itemAudit} />}
            </Stack>
            {!!issue && showDetailsPanel &&
               <div style={{
                  position: "fixed", top: 0, right: 0, bottom: 0, width: "30%", minWidth: 440,
                  background: modeColors.content, borderLeft: "1px solid rgba(128,128,128,0.2)",
                  boxShadow: "-4px 0 12px rgba(0,0,0,0.25)", zIndex: 100,
                  overflowY: "auto", display: "flex", flexDirection: "column"
               }}>
                  <Stack horizontal verticalAlign="center" style={{
                     position: "sticky", top: 0, zIndex: 1, background: modeColors.content,
                     borderBottom: "1px solid rgba(128,128,128,0.15)", flexShrink: 0, padding: "0 4px 0 12px"
                  }}>
                     <Text style={{ fontSize: 12, fontWeight: 600 }}>Issue Details</Text>
                     <Stack grow />
                     <IconButton iconProps={{ iconName: "ChevronRight" }} title="Collapse issue details" ariaLabel="Collapse issue details"
                        onClick={() => setShowDetailsPanel(false)} styles={{ root: { width: 24, height: 24, margin: 4 } }} />
                  </Stack>
                  <TestIssueDetailsCompact issue={issue} testNames={testNames} phases={phases} streamsResolved={streamsResolved} />
               </div>
            }
            {!!issue && !showDetailsPanel &&
               <ActionButton iconProps={{ iconName: "ChevronLeft" }} text="Issue Details"
                  title="Show issue details" ariaLabel="Show issue details"
                  onClick={() => setShowDetailsPanel(true)}
                  styles={{
                     root: {
                        position: "fixed", top: 80, right: 0, zIndex: 100, height: 32,
                        background: modeColors.content, border: "1px solid rgba(128,128,128,0.2)", borderRight: "none",
                        borderRadius: "4px 0 0 4px"
                     },
                     label: { fontWeight: 600 }
                  }} />
            }
         </Stack>

}
