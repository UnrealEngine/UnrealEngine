// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DetailsList, DetailsListLayoutMode, FontIcon, IColumn, SelectionMode, Stack, Text, TooltipHost } from "@fluentui/react";
import { getHordePlugins } from "hordePlugins";
import { observer } from "mobx-react-lite";
import React, { useEffect } from "react";
import backend from "../../backend";
import { AuthMethod, ServerStatusResponse, ServerStatusResult, ServerStatusSubsystem } from "../../backend/Api";
import { PollBase } from "../../backend/PollBase";
import { useWindowSize } from "../../base/utilities/hooks";
import { getShortNiceTime } from "../../base/utilities/timeUtils";
import { getHordeStyling } from "../../styles/Styles";
import { Breadcrumbs } from "../Breadcrumbs";
import { TopNav } from "../TopNav";
import dashboard, { StatusColor } from "../../backend/Dashboard";
import { Link } from 'react-router-dom';

class ServerHandler extends PollBase {

   constructor(pollTime = 5000) {

      super(pollTime);

   }

   clear() {
      this.status = undefined;
      super.stop();
   }

   async poll(): Promise<void> {

      try {

         this.status = await backend.getServerStatus();

         this.setUpdated();

      } catch (err) {

      }

   }

   status?: ServerStatusResponse;
}

const handler = new ServerHandler();

const ServerPanel: React.FC = observer(() => {

   useEffect(() => {

      handler.start();

      return () => {
         handler.clear();
      };

   }, []);

   const { modeColors, hordeClasses } = getHordeStyling();

   // subscribe
   if (handler.updated) { };

   if (!handler.status) {
      return null;
   }

   const statusColors = dashboard.getStatusColors();
   const perforceServerUrl = "/perforce/servers"
   const databaseAuditUrl = "/audit/database"

   // The MongoIndexes subsystem is folded into the MongoDB row rather than shown separately; the row
   // reflects the worse of the two states and links to the database audit log
   const severity = (result?: ServerStatusResult) => {
      switch (result) {
         case ServerStatusResult.Unhealthy: return 3;
         case ServerStatusResult.Degraded: return 2;
         case ServerStatusResult.Healthy: return 1;
         default: return 0;
      }
   };
   const mongoIndexes = handler.status.statuses.find(s => s.name === "MongoIndexes");
   const mongoIndexesUpdate = mongoIndexes?.updates.length ? mongoIndexes.updates[0] : undefined;

   const effectiveUpdate = (status: ServerStatusSubsystem) => {
      const update = status.updates.length > 0 ? status.updates[0] : undefined;
      if (status.name === "MongoDB" && severity(mongoIndexesUpdate?.result) > severity(update?.result)) {
         return mongoIndexesUpdate;
      }
      return update;
   };

   const columns = [
      {
         key: 'column_service', name: 'Service', fieldName: 'name', minWidth: 180, maxWidth: 180, isResizable: false, onRender: (status: ServerStatusSubsystem) => {

            let color = statusColors.get(StatusColor.Skipped)!;

            const update = effectiveUpdate(status);
            if (update) {
               if (update.result === ServerStatusResult.Healthy) {
                  color = statusColors.get(StatusColor.Success)!;
               }
               if (update.result === ServerStatusResult.Unhealthy) {
                  color = statusColors.get(StatusColor.Failure)!;
               }
               if (update.result === ServerStatusResult.Degraded) {
                  color = statusColors.get(StatusColor.Warnings)!;
               }
            }

            let name = <Text variant="small">{status.name}</Text>;
            if (status.name === "Perforce") {
               name = <Link to={perforceServerUrl}>{name}</Link>;
            }
            else if (status.name === "MongoDB") {
               name = <Link to={databaseAuditUrl}>{name}</Link>;
            }

            return <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 6 }} verticalFill>
               <FontIcon style={{ color: color, fontSize: 13 }} iconName="Square" />
               {name}
            </Stack>

         }
      },
      {
         key: 'column_status', name: 'Status', minWidth: 180, maxWidth: 180, isResizable: false, onRender: (status: ServerStatusSubsystem) => {

            const update = effectiveUpdate(status);
            if (!update) {
               return <Stack horizontalAlign="start" verticalAlign="center" verticalFill>
                  <Text>No Status</Text>
               </Stack>;
            }
            return <Stack horizontalAlign="start" verticalAlign="center" verticalFill>
               <Text>{update.result}</Text>
            </Stack>;
         }
      },
      {
         key: 'column_time', name: 'Time', minWidth: 240, maxWidth: 240, isResizable: false, onRender: (status: ServerStatusSubsystem) => {
            const update = effectiveUpdate(status);
            if (!update) {
               return null;
            }

            return <Stack horizontalAlign="start" verticalAlign="center" verticalFill>
               <Text>{getShortNiceTime(update.updatedAt, true, true, true)}</Text>
            </Stack>;
         }
      }, {
         key: 'column_message', name: 'Message', minWidth: 120, isResizable: false, isMultline: true, onRender: (status: ServerStatusSubsystem) => {
            const update = effectiveUpdate(status);
            if (!update) {
               return null;
            }

            if (!update.message?.length) {
               return null;
            }

            let message = <Text>{update.message ?? ""}</Text>;
            if (status.name === "Perforce") {
               message = <Text>{update.message.replace(/\.$/, ",") ?? ""} see <Link to={perforceServerUrl}>server status</Link>.</Text>;
            }
            else if (status.name === "MongoDB") {
               // Insights endpoints are admin-only, so the link only shows for admins
               const insightsEnabled = (dashboard.hordeGenericAdmin || dashboard.authMethod === AuthMethod.Anonymous) && getHordePlugins().find(p => p.id === "structuredanalytics")?.enabled;
               message = <Text>{update.message.replace(/\.$/, ",") ?? ""} see <Link to={databaseAuditUrl}>audit log</Link>{!!insightsEnabled && <span> or <Link to="/structuredanalytics/database">database insights</Link></span>}.</Text>;
            }

            return <TooltipHost content={update.message} styles={{ root: { display: 'inline-block' } }} ><Stack horizontalAlign="start" verticalAlign="center" verticalFill>
               {message}
            </Stack></TooltipHost>;
         }
      }
   ];

   let status = handler.status?.statuses.filter(s => s.name !== "MongoIndexes");

   status = status.sort((a, b) => {
      return a.name.localeCompare(b.name)
   });

   const renderItem = (item: any, index?: number, column?: IColumn) => {
      if (!column?.fieldName) {
         return null;
      }
      return <Text style={{ color: modeColors.text }}>{item[column?.fieldName]}</Text>
   };

   return (<Stack className={hordeClasses.raised} >
      <Stack styles={{ root: { paddingLeft: 12, paddingRight: 12, paddingBottom: 12, width: "100%" } }} >
         <Stack>
            <DetailsList
               items={status}
               columns={columns}
               selectionMode={SelectionMode.none}
               layoutMode={DetailsListLayoutMode.justified}
               compact={true}
               onRenderItemColumn={renderItem}
            />
         </Stack>
      </Stack>
   </Stack>);
});


export const ServerStatusView: React.FC = () => {

   const windowSize = useWindowSize();
   const vw = Math.max(document.documentElement.clientWidth, window.innerWidth || 0);
   const centerAlign = vw / 2 - 720;

   const { hordeClasses, modeColors } = getHordeStyling();

   const key = `windowsize_view_${windowSize.width}_${windowSize.height}`;

   return <Stack className={hordeClasses.horde}>
      <TopNav />
      <Breadcrumbs items={[{ text: 'Status' }]} />
      <Stack styles={{ root: { width: "100%", backgroundColor: modeColors.background } }}>
         <Stack style={{ width: "100%", backgroundColor: modeColors.background }}>
            <Stack style={{ position: "relative", width: "100%", height: 'calc(100vh - 148px)' }}>
               <div style={{ overflowX: "auto", overflowY: "visible" }}>
                  <Stack horizontal style={{ paddingTop: 30, paddingBottom: 48 }}>
                     <Stack key={`${key}`} style={{ paddingLeft: centerAlign }} />
                     <Stack style={{ width: 1440 }}>
                        <ServerPanel />
                     </Stack>
                  </Stack>
               </div>
            </Stack>
         </Stack>
      </Stack>
   </Stack>
};

