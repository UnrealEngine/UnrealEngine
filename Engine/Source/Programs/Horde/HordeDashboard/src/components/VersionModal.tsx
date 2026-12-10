// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
import { DefaultButton, DetailsList, DetailsListLayoutMode, IColumn, IconButton, Label, Modal, PrimaryButton, SelectionMode, Stack, Text } from '@fluentui/react';
import React, { useState } from 'react';
import backend from '../backend';
import { GetServerInfoResponse } from '../backend/Api';
import { copyToClipboardAsync } from '../base/utilities/clipboard';
import { getHordeStyling } from '../styles/Styles';
import { formatVersionsForClipboard, GeneralItem, pluginHeadingName } from './VersionModalUtilities';

export const VersionModal: React.FC<{ show: boolean, onClose: () => void }> = ({ show, onClose }) => {

   const [version, setVersion] = useState<{ serverInfo?: GetServerInfoResponse, querying?: boolean }>({});
   const [versionsCopied, setVersionsCopied] = useState(false);
   const { hordeClasses } = getHordeStyling();

   const close = () => {
      onClose();
   };

   if (!version.serverInfo && !version.querying) {

      setVersion({ querying: true });

      (async () => {

         const serverInfo = await backend.getServerInfo();

         setVersion({ serverInfo: serverInfo })
      })()

   }

   const versionItems: GeneralItem[] = [];

   const columns = [
      // Wide enough for a 20 character plugin name.
      { key: 'column1', name: 'Name', fieldName: 'name', minWidth: 170, maxWidth: 170 },
      // Version strings are short, and justified layout hands the slack to the last column, so
      // capping this tightly is what keeps the ACLs column from being ellipsized.
      { key: 'column2', name: 'Value', fieldName: 'value', minWidth: 100, maxWidth: 150 },
      { key: 'column3', name: 'User ACLs', fieldName: 'userAcls', minWidth: 200, maxWidth: 400 },
   ];

   let dashboardVersion: string | undefined;

   try {
      // note: this must be exactly `import.meta.env.VITE_VERSION_INFO`
      // as webpack does a simple find and replace to the value in the .env
      // so import?.meta?.env?.VITE_VERSION_INFO for example is invalid
      dashboardVersion = import.meta.env.VITE_VERSION_INFO;
   } catch (reason) {
      console.log("Process env error:", reason);
   }

   if (dashboardVersion) {
      versionItems.push({ name: "Dashboard", value: dashboardVersion });
   }

   versionItems.push({ name: "Server", value: version.serverInfo?.serverVersion ?? "Querying" });

   if (version.serverInfo?.agentVersion) {
      versionItems.push({ name: "Agent", value: version.serverInfo?.agentVersion });
   }

   if (version.serverInfo?.plugins?.length) {

      versionItems.push({ name: pluginHeadingName, value: "" });

      version.serverInfo?.plugins.forEach(p => {
         versionItems.push({ name: p.name, value: p.version ?? "", userAcls: p.userAcls });
      })
   
   }


   const onRenderItemColumn = (item: GeneralItem, _index?: number, columnIn?: IColumn) => {

      const column = columnIn!;

      switch (column.name) {
         case 'Name':
            return <Text variant="medium" styles={{ root: { fontFamily: "Horde Open Sans SemiBold" } }}>{item.name}</Text>
         case 'Value':
            if (item.value) {
               return <Text variant="medium" styles={{ root: { fontFamily: "Horde Open Sans SemiBold" } }}>{item.value}</Text>
            }
            break;
         case 'User ACLs':
            if (item.userAcls === undefined) {
               return null; // Plugin doesn't use ACLs
            }
            if (item.userAcls.length === 0) {
               return <Text variant="small" styles={{ root: { fontFamily: "Horde Open Sans Regular", color: "#888" } }}>None</Text>
            }
            return <Text variant="small" styles={{ root: { fontFamily: "Horde Open Sans Regular" } }}>{item.userAcls.join(", ")}</Text>
      }

      return null;
   }


   // maxHeight rather than a fixed height, so a server with only a handful of plugins still gets a
   // small modal. hordeClasses.modal turns off the overflow Fluent puts on main, so this bound clips
   // rather than scrolls - the list bound below is what keeps content from ever reaching it.
   return <Modal className={hordeClasses.modal} isOpen={show} styles={{ main: { padding: 4, width: 800, maxHeight: "calc(100vh - 80px)" } }} onDismiss={() => { if (show) close() }}>
      <Stack tokens={{ childrenGap: 12 }}>
         <Stack horizontal styles={{ root: { paddingLeft: 12 } }}>
            <Stack grow style={{ paddingTop: 12, paddingLeft: 8 }}>
               <Label style={{ fontSize: 18, fontWeight: 400, fontFamily: "Horde Open Sans SemiBold" }}>Horde Versions</Label>
            </Stack>
            <Stack style={{ paddingRight: 4, paddingTop: 4 }}>
               <IconButton
                  iconProps={{ iconName: 'Cancel' }}
                  ariaLabel="Close popup modal"
                  onClick={() => { close(); }}
               />
            </Stack>
         </Stack>

         <Stack tokens={{ childrenGap: 32 }} style={{ paddingLeft: 8 }}>

            <Stack horizontal>
               <Stack style={{ minWidth: 760 }}>
                  {/* Scroll the list rather than the modal, so the title bar and the Ok button stay
                      on screen no matter how many plugins the server has loaded. The 260 is the
                      modal's own 80 plus the ~150 of title bar and footer that sit outside this
                      div, so the list always stops short of the maxHeight set on main. */}
                  <div style={{ overflowY: 'auto', overflowX: 'hidden', maxHeight: "calc(100vh - 260px)" }} data-is-scrollable={true}>
                     <DetailsList
                        items={versionItems}
                        columns={columns}
                        setKey="set"
                        layoutMode={DetailsListLayoutMode.justified}
                        isHeaderVisible={false}
                        selectionMode={SelectionMode.none}
                        onRenderItemColumn={onRenderItemColumn}
                     />
                  </div>
               </Stack>
            </Stack>

         </Stack>

         <Stack styles={{ root: { padding: 12 } }}>
            <Stack horizontal tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 12, paddingLeft: 8, paddingBottom: 8 } }}>
               <Stack grow />
               {/* Disabled until the fetch lands, so a copy can never capture the "Querying" placeholder. */}
               <DefaultButton text={versionsCopied ? "Copied!" : "Quick Copy"} style={{ width: 110 }} disabled={!version.serverInfo}
                  onClick={async () => {
                     // Only confirm on a copy that actually landed - copyToClipboardAsync falls back to
                     // execCommand in non secure contexts, and that can still fail.
                     const copied = await copyToClipboardAsync(formatVersionsForClipboard(versionItems));
                     if (copied) {
                        setVersionsCopied(true);
                        setTimeout(() => setVersionsCopied(false), 5000);
                     }
                  }} />
               <PrimaryButton text="Ok" disabled={false} onClick={() => { close(); }} />
            </Stack>
         </Stack>
      </Stack>
   </Modal>;

};
