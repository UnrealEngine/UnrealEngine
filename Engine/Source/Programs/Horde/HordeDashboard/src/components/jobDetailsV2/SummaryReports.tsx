// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Link, Stack } from '@fluentui/react';
import React, { useState } from 'react';
import { Markdown } from '../../base/components/Markdown';

const MAX_VISIBLE_SUMMARY_REPORTS = 5;

export const SummaryReports: React.FC<{ reports: string[] }> = ({ reports }) => {

   const [expanded, setExpanded] = useState(false);

   const hidden = reports.length - MAX_VISIBLE_SUMMARY_REPORTS;
   const visible = (expanded || hidden <= 0) ? reports : reports.slice(0, MAX_VISIBLE_SUMMARY_REPORTS);

   return <Stack tokens={{ childrenGap: 4 }}>
      <Markdown>{visible.join("")}</Markdown>
      {hidden > 0 && <Stack horizontal>
         <Link aria-expanded={expanded} styles={{ root: { fontSize: 13, fontFamily: "Horde Open Sans Regular", opacity: 0.75 } }} onClick={() => setExpanded(!expanded)}>
            {expanded ? "Show less" : `Show ${hidden} more ${hidden === 1 ? "report" : "reports"}...`}
         </Link>
      </Stack>}
   </Stack>;
};
