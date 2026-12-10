// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { IRawStyle, Text } from '@fluentui/react';
import { observer } from 'mobx-react-lite';
import React, { useLayoutEffect, useRef, useState } from 'react';
import { GetDashboardHolidayResponse } from '../backend/Api';
import dashboard from '../backend/Dashboard';
import { holidayHeaderUrl, holidayImageFit, holidayNoticeColors, splitHolidayName } from '../base/utilities/holidayUtils';

type HolidayProps = { holiday: GetDashboardHolidayResponse | undefined };

/** Layout the breadcrumb band takes on while a holiday is shown; spread in only when a holiday is set. */
export const holidayBandStyles: { band: IRawStyle, column: IRawStyle, noticeWrapper: React.CSSProperties } = {
   // Containing block and clip for the absolutely positioned image and notice layers.
   band: { position: 'relative', overflow: 'hidden' },
   // The 1440px content column sits above the image layer (zIndex 0) and below the notice (zIndex 2).
   column: { position: 'relative', zIndex: 1 },
   noticeWrapper: { position: "absolute", top: 0, bottom: 0, left: 0, right: 0, margin: "auto", width: 1440, maxWidth: "100%", pointerEvents: "none", zIndex: 2 }
};

/**
 * Image layer for the breadcrumb band. The band must be position: relative with overflow hidden.
 * A picture narrower than the band keeps its size, anchored right in the 1440px content column;
 * anything else fills and crops the band.
 */
export const HolidayBandImage: React.FC<HolidayProps> = ({ holiday }) => {

   const headerUrl = holiday ? holidayHeaderUrl(holiday) : undefined;
   const layerRef = useRef<HTMLDivElement>(null);
   const [imageWidth, setImageWidth] = useState(0);
   const [bandWidth, setBandWidth] = useState(0);

   // The layer only exists while there is an image, so re-run when that changes.
   const hasImage = !!headerUrl;
   useLayoutEffect(() => {
      const layer = layerRef.current;
      if (!layer) {
         return;
      }
      setBandWidth(layer.clientWidth);
      const resizeObserver = new ResizeObserver(() => setBandWidth(layer.clientWidth));
      resizeObserver.observe(layer);
      return () => resizeObserver.disconnect();
   }, [hasImage]);

   if (!holiday || !headerUrl) {
      return null;
   }

   // Invisible until both widths are known, so the layout never flashes from one mode to the other.
   const measured = imageWidth > 0 && bandWidth > 0;
   const natural = holidayImageFit(imageWidth, bandWidth) === "natural";

   // One tree for both modes: the wrapper stays mounted and only becomes display: contents in cover mode,
   // so React keeps the same <img> when a resize crosses the image width. Two branches with different parents
   // would unmount and recreate it, re-decode it, fire onLoad again and could flash a frame with the layer visible.
   // natural: image narrower than the band, shown at natural size anchored right inside a 1440px column.
   // cover: image fills and crops the band.
   const imageStyle: React.CSSProperties = natural
      ? { position: "absolute", right: 0, top: "50%", transform: "translateY(-50%)", width: "auto", height: "auto", maxWidth: "none", maxHeight: "none" }
      : { position: "absolute", top: 0, left: 0, width: "100%", height: "100%", objectFit: "cover", objectPosition: "center" };

   return (
      <div ref={layerRef} style={{ position: "absolute", top: 0, left: 0, width: "100%", height: "100%", overflow: "hidden", pointerEvents: "none", zIndex: 0, opacity: measured ? 1 : 0 }}>
         <div style={{ position: "relative", width: 1440, maxWidth: "100%", height: "100%", margin: "0 auto", ...(natural ? {} : { display: "contents" }) }}>
            <img alt="" src={headerUrl} onLoad={e => setImageWidth(e.currentTarget.naturalWidth)} style={imageStyle} />
         </div>
      </div>
   );
};

/** Theme notice, anchored bottom-right of its positioned parent; takes no layout space. */
export const HolidayNotice: React.FC<HolidayProps> = observer(({ holiday }) => {

   // subscribe
   if (dashboard.updated) { }

   if (!holiday) {
      return null;
   }

   const colors = holidayNoticeColors(dashboard.darktheme);
   const { before, text, after } = splitHolidayName(holiday.name);

   if (!text) {
      return null;
   }

   // Spaces in the name stay outside the box and, right-aligned, shift the visible text sideways.
   return (
      <Text variant="small" style={{ position: "absolute", right: 0, bottom: 0, whiteSpace: "pre", pointerEvents: "none" }}>
         <span>{before}</span>
         <span style={{ display: "inline-block", padding: "1px 6px", backgroundColor: colors.background, color: colors.text }}>{text}</span>
         <span>{after}</span>
      </Text>
   );
});
