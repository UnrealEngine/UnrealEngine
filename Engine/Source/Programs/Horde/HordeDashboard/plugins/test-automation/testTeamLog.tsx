// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
import { useParams } from "react-router-dom";
import { useEffect, useMemo, useState } from "react";
import { Stack } from "@fluentui/react";
import { AuditLine, AuditLogPanel, ItemAuditLogConfig } from "horde/components/AuditLog";
import { TopNav } from "horde/components/TopNav";
import { getHordeStyling } from "horde/styles/Styles";
import { getTestTeamLogHistoryV2 } from "./api";
import { testTeamHandler } from "./testTeam";

class TestTeamLogLine extends AuditLine {

}

export const TestTeamLogView: React.FC = () => {

   const { teamId } = useParams<{ teamId: string }>();
   const [teamName, setTeamName] = useState<string | undefined>(undefined);

   // an unregistered team keeps its log, the id stands in for the name
   useEffect(() => {
      if (teamId) {
         testTeamHandler.query().then(() => {
            setTeamName(testTeamHandler.getTestTeam(teamId)?.name ?? teamId);
         });
      }
   }, [teamId]);

   const { hordeClasses } = getHordeStyling();

   const itemAudit: ItemAuditLogConfig | undefined = useMemo(() => !teamId || !teamName ? undefined : {
      id: teamId,
      lineFactory: (entry, search) => new TestTeamLogLine(entry, search),
      getHistory: (teamId, minTime, maxTime) => getTestTeamLogHistoryV2(teamId, { minTime: minTime?.toISOString(), maxTime: maxTime?.toISOString(), count: 8192 * 2 }),
      breadCrumbs: [
         {text: `Test Health`},
         {text: `Team Log - ${teamName}`}
      ]
   }, [teamId, teamName]);

   return <Stack className={hordeClasses.horde}>
            <TopNav />
            <Stack>
               {!!itemAudit && <AuditLogPanel itemAudit={itemAudit} />}
            </Stack>
         </Stack>

}
