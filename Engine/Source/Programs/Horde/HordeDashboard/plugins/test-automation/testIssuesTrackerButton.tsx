// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Stack, Text, FontIcon, TooltipHost } from "@fluentui/react";
import React from "react";
import dashboard from "horde/backend/Dashboard";
import { testIssueColor } from "./testAutomationIssueList";
import { handleLinkClick } from "./testAutomationLinks";

// preflight: the chip opens the preflight issue tracker instead of the test issue tracker
type TrackerButtonProps = { knownIssueCount: number, unacknowledgedCount: number, onClick: () => void, href?: string, preflight?: boolean };

export const TestIssuesTrackerButton: React.FC<TrackerButtonProps> = ({ knownIssueCount, unacknowledgedCount, onClick, href, preflight }) => {

    const failureButtonTextColor = "#F9F9FB";
    const iconName = preflight ? 'BranchPullRequest' : 'Bug';

    const chip =
        <TooltipHost content={preflight ? 'Open preflight issue tracker' :
            `Open test issue tracker (${` ${unacknowledgedCount > 0 ? unacknowledgedCount + ' new ':''}`}${knownIssueCount > 0
                ? knownIssueCount + ' known ' : ''})`}>
            <Stack key={`ts-${knownIssueCount}-${unacknowledgedCount}`} horizontal verticalAlign='center'
                style={{ height: 28, borderRadius: 4, overflow: 'hidden', cursor: 'pointer' }}
                onClick={href ? undefined : onClick}>
                <Stack horizontalAlign='center' verticalAlign='center' style={{ width: 28, height: 28, color: failureButtonTextColor, backgroundColor: testIssueColor(unacknowledgedCount > 0) }}>
                    <FontIcon style={{ fontSize: 19 }} iconName={iconName} />
                </Stack>
                {/* one chip split vertically: new on top, known at the bottom */}
                {(!!knownIssueCount || !!unacknowledgedCount) &&
                    <Stack style={{ width: 24 }}>
                        {[{ count: unacknowledgedCount, isNew: true }, { count: knownIssueCount, isNew: false }].map(({ count, isNew }) =>
                            <Stack key={isNew ? 'new' : 'known'} horizontalAlign='center' verticalAlign='center'
                                style={{ height: 14, backgroundColor: count > 0 ? testIssueColor(isNew) : (dashboard.darktheme ? '#ffffff0f' : '#0000000f') }}>
                                <Text style={{ fontSize: 10, lineHeight: '14px', fontWeight: 600, color: count > 0 ? failureButtonTextColor : undefined, opacity: count > 0 ? 1 : 0.5 }}>{count}</Text>
                            </Stack>
                        )}
                    </Stack>
                }
            </Stack>
        </TooltipHost>;

    if (!href) return chip;

    return <a href={href} style={{ textDecoration: 'none', color: 'inherit' }} onClick={(ev) => handleLinkClick(ev, onClick)}>{chip}</a>;
};
