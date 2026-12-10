// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type GeneralItem = {
   name: string;
   value?: string;
   userAcls?: string[];
}

// The "Plugins:" entry is a separator pseudo-row rather than data, so it is emitted on its own
// line and kept out of the column width calculation.
export const pluginHeadingName = "Plugins:";

// Renders the version modal's items as column aligned plain text.
export const formatVersionsForClipboard = (items: GeneralItem[]): string => {

   const dataItems = items.filter(item => item.name !== pluginHeadingName);

   const nameWidth = Math.max(...dataItems.map(item => item.name.length), 0);
   const valueWidth = Math.max(...dataItems.map(item => (item.value ?? "").length), 0);

   const lines = ["Horde Versions", ""];

   items.forEach(item => {

      if (item.name === pluginHeadingName) {
         lines.push("", pluginHeadingName);
         return;
      }

      const name = item.name.padEnd(nameWidth);
      const value = item.value ?? "";

      // A plugin that doesn't use ACLs reports undefined, and gets no ACLs column at all.
      if (item.userAcls === undefined) {
         lines.push(`${name}   ${value}`.trimEnd());
         return;
      }

      const acls = item.userAcls.length ? item.userAcls.join(", ") : "None";
      lines.push(`${name}   ${value.padEnd(valueWidth)}   ACLs: ${acls}`);
   });

   return lines.join("\n");
}
