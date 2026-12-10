// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { hiddenContentStyle, IModalStyles, mergeStyleSets } from "@fluentui/react";
import dashboard from "../../backend/Dashboard";
import { getHordeTheme } from "../../styles/theme";
import { DARK_DEPTH_CASING, EDGE_DEPTH_COLORS, GraphEdgePalette, LIGHT_DEPTH_CASING } from "./rendering/GraphEdgeStyle";

/** Colors used inside the SVG, where class names don't apply. */
export type GraphPalette = GraphEdgePalette & {
   muted: string;
   border: string;
};

/** Below this viewport width the inspector overlays the graph instead of sitting beside it. */
const NARROW_LAYOUT = "@media (max-width: 800px)";

function createGraphStyles(dark: boolean) {
   const theme = getHordeTheme();
   const palette: GraphPalette = {
      text: theme.semanticColors.bodyText,
      muted: theme.palette.neutralSecondary,
      background: theme.horde.contentBackground,
      accent: theme.semanticColors.link,
      border: theme.palette.neutralTertiaryAlt,
      casing: dark ? DARK_DEPTH_CASING : LIGHT_DEPTH_CASING,
      depthColors: EDGE_DEPTH_COLORS,
   };
   const surface = { background: theme.horde.neutralBackground, border: `1px solid ${theme.horde.dividerColor}` };

   const modal: Partial<IModalStyles> = {
      main: {
         width: "calc(100vw - 32px)",
         height: "calc(100vh - 32px)",
         maxWidth: "none",
         maxHeight: "none",
         margin: 16,
         overflow: "hidden",
         background: palette.background,
         selectors: {
            "@media (max-width: 600px), (max-height: 480px)": { width: "100vw", height: "100vh", margin: 0 },
         },
      },
      scrollableContent: { height: "100%", maxHeight: "none", overflow: "hidden" },
   };

   const classes = mergeStyleSets({
      root: { display: "flex", flexDirection: "column", height: "100%", minWidth: 0, minHeight: 0, color: palette.text },
      header: { display: "flex", alignItems: "center", gap: 12, flex: "0 0 auto", padding: "8px 12px 0 20px" },
      headerSubtitle: { flex: "1 1 auto", minWidth: 0, overflow: "hidden", whiteSpace: "nowrap", textOverflow: "ellipsis", opacity: .8 },
      workspace: { display: "flex", flexDirection: "column", gap: 8, flex: "1 1 auto", minWidth: 0, minHeight: 0, padding: 12 },
      summary: { fontSize: 12, lineHeight: "20px", minHeight: 20, overflow: "hidden", whiteSpace: "nowrap", textOverflow: "ellipsis" },
      body: { position: "relative", display: "flex", flex: "1 1 auto", minWidth: 0, minHeight: 0, overflow: "hidden" },
      canvas: {
         position: "relative", flex: "1 1 auto", minWidth: 0, minHeight: 0, overflow: "hidden", outline: "none",
         selectors: { ":focus-visible": { boxShadow: `inset 0 0 0 2px ${palette.accent}` } },
      },
      canvasMessage: { position: "absolute", top: 16, left: 16, right: 16, zIndex: 2 },
      // Keyboard focus ring of a graph node; pointer focus doesn't show it.
      focusRing: { visibility: "hidden", selectors: { "[data-dependency-node]:focus-visible > &": { visibility: "visible" } } },
      toolbar: { flex: "0 0 auto" },
      searchOption: { display: "flex", alignItems: "center", gap: 6, minWidth: 0, overflow: "hidden", whiteSpace: "nowrap" },
      searchOptionDetail: { color: palette.muted, fontSize: 12, overflow: "hidden", textOverflow: "ellipsis" },
      inspector: {
         ...surface,
         display: "flex", flexDirection: "column", flex: "0 0 360px", width: 360, minHeight: 0, zIndex: 3,
         selectors: { [NARROW_LAYOUT]: { position: "absolute", top: 0, right: 0, bottom: 0, width: "min(360px, calc(100% - 40px))" } },
      },
      inspectorHeader: { display: "flex", alignItems: "flex-start", gap: 8, padding: "8px 8px 4px 12px" },
      inspectorHeading: {
         display: "flex", alignItems: "center", gap: 8, flex: "1 1 auto", minWidth: 0, margin: 0, fontSize: 16, lineHeight: "22px",
         fontWeight: 600, overflowWrap: "anywhere", outline: "none",
         selectors: { ":focus-visible": { outline: `2px solid ${palette.accent}`, outlineOffset: 2 } },
      },
      inspectorBody: {
         flex: "1 1 auto", minHeight: 0, overflowY: "auto", overscrollBehavior: "contain", padding: "4px 12px 12px", fontSize: 12,
      },
      inspectorRail: {
         ...surface, display: "flex", flexDirection: "column", alignItems: "center", flex: "0 0 40px", paddingTop: 4, zIndex: 3,
      },
      paragraph: { margin: "4px 0" },
      metadata: { display: "grid", gridTemplateColumns: "max-content minmax(0, 1fr)", gap: "4px 8px", margin: "8px 0" },
      metadataValue: { margin: 0, overflowWrap: "anywhere" },
      section: {
         marginTop: 10,
         selectors: {
            "> summary": { cursor: "pointer", fontSize: 14, fontWeight: 600, lineHeight: "24px" },
            "> summary:focus-visible": { outline: `2px solid ${palette.accent}`, outlineOffset: 2 },
         },
      },
      groupHeading: { margin: "6px 0 2px", fontSize: 12, fontWeight: 600 },
      list: { margin: 0, paddingLeft: 0, listStyle: "none" },
      bulletList: { margin: "2px 0", paddingLeft: 20 },
      relationship: {
         display: "flex", alignItems: "flex-start", gap: 8, width: "100%", padding: "4px 2px", border: 0, background: "transparent",
         textAlign: "left", font: "inherit", color: "inherit", cursor: "pointer",
         selectors: {
            ":hover": { background: theme.palette.neutralLighter },
            ":focus-visible": { outline: `2px solid ${palette.accent}`, outlineOffset: -2 },
         },
      },
      // The modal renders in a layer outside the dashboard root, so its global link color doesn't apply.
      link: { color: theme.semanticColors.link, selectors: { ":hover": { color: theme.semanticColors.linkHovered } } },
      relationshipName: { display: "block", color: theme.semanticColors.link, fontSize: 13, overflowWrap: "anywhere" },
      relationshipNote: { display: "block", color: palette.muted },
      screenReaderOnly: hiddenContentStyle,
      legend: {
         display: "flex", alignItems: "center", gap: 16, flex: "0 0 auto", minHeight: 28,
         overflowX: "auto", whiteSpace: "nowrap", fontSize: 12,
      },
      legendItem: { display: "inline-flex", alignItems: "center", gap: 4 },
   });

   return { classes, palette, modal };
}

let cached: { dark: boolean; styles: ReturnType<typeof createGraphStyles> } | undefined;

/** Theme-aware class names and SVG colors. Must not be called at module scope (the dashboard theme isn't loaded yet). */
export function getGraphStyles(): ReturnType<typeof createGraphStyles> {
   const dark = dashboard.darktheme;
   if (cached?.dark !== dark) {
      cached = { dark, styles: createGraphStyles(dark) };
   }
   return cached.styles;
}
