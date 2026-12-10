// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DirectionalHint, FontIcon, IContextualMenuItem, IContextualMenuItemProps, IContextualMenuItemRenderFunctions, TooltipHost } from '@fluentui/react';
import React from 'react';
import { GetArtifactResponse } from '../../backend/Api';
import { getArtifactPendingText, getArtifactUnavailableText } from './ArtifactRetention';
import { getArtifactTypeName } from './ArtifactTypes';

// The artifact types every step declares, in the order the Artifacts menu lists them.  A step which
// produced none of these still shows all three, greyed out, so add a type here, and a display name in
// ArtifactTypes, and both the step details and log view menus pick it up.
const stepArtifactTypes: { type: string, iconName: string }[] = [
   { type: "step-saved", iconName: "Folder" },
   { type: "step-output", iconName: "MenuOpen" },
   { type: "step-trace", iconName: "SearchTemplate" },
];

// Fluent gives a disabled menu item pointerEvents: none (ContextualMenu.cnstyles rootDisabled), so
// the glyph has to re-enable them for itself to be hoverable.  The item stays disabled either way,
// ContextualMenuBase.executeItemClick returns early on item.disabled before any onClick runs.  The
// tooltip id is keyed on the artifact type, which is unique within the menu, because the menu is
// rebuilt on every render and an id which changes with it breaks the aria link to the item.
const renderUnavailableContent = (type: string, tooltip: string) => {

   return (props: IContextualMenuItemProps, defaultRenders: IContextualMenuItemRenderFunctions) => {

      return <React.Fragment>
         {defaultRenders.renderItemIcon(props)}
         {defaultRenders.renderItemName(props)}
         <TooltipHost
            content={tooltip}
            id={`artifact_menu_tooltip_${type}`}
            directionalHint={DirectionalHint.rightCenter}
            styles={{ root: { pointerEvents: "auto", display: "inline-flex", alignItems: "center", paddingLeft: 8 } }}>
            <FontIcon iconName="Info" style={{ fontSize: 12 }} />
         </TooltipHost>
      </React.Fragment>;
   }
}

/** Items for a step's Artifacts menu.  The fixed types are always listed, greyed with an explanatory
 *  glyph where the step has no artifact of that type, followed by any custom types it did produce.
 *  stepFinished picks the wording for that glyph, as retention cannot be the reason an artifact is
 *  missing from a step which is still running.  onSelect is given the artifact type to browse to. */
export const getStepArtifactMenuItems = (artifacts: GetArtifactResponse[] | undefined, stepFinished: boolean, onSelect: (type: string) => void): IContextualMenuItem[] => {

   const items: IContextualMenuItem[] = [];

   stepArtifactTypes.forEach(t => {

      const available = !!artifacts?.find(a => a.type === t.type);

      const text = getArtifactTypeName(t.type) ?? t.type;

      const unavailableText = stepFinished ? getArtifactUnavailableText(t.type, text) : getArtifactPendingText(text);

      items.push({
         key: `stepops_artifacts_${t.type}`,
         text: text,
         iconProps: { iconName: t.iconName },
         disabled: !available,
         onRenderContent: available ? undefined : renderUnavailableContent(t.type, unavailableText),
         onClick: () => { onSelect(t.type) }
      });
   });

   const known = new Set<string>(stepArtifactTypes.map(t => t.type));

   const custom = artifacts?.filter(a => !known.has(a.type)).sort((a, b) => a.type.localeCompare(b.type));

   custom?.forEach(c => {
      items.push({
         key: `stepops_artifacts_${c.type}`,
         text: c.description ?? c.name,
         iconProps: { iconName: "Clean" },
         onClick: () => { onSelect(c.type) }
      });
   });

   return items;
}
