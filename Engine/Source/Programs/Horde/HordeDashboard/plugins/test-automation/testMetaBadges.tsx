// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Stack, Text } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React from "react";
import dashboard from "horde/backend/Dashboard";
import { DomainNameColors } from "./testAutomationCommon";
import { TestDataHandler } from "./testData";
import { booleanColors } from "./testHealthData";
import { testTeamHandler } from "./testTeam";

export const profileColors = new DomainNameColors();
export const teamColors = new DomainNameColors();
export const harnessColors = new DomainNameColors();

// an alias shows and sorts as the registered name
export const teamLabel = (text?: string) => text ? (testTeamHandler.resolve(text)?.name ?? text) : undefined;

export const healthBadgeBackground = () => dashboard.darktheme ? "#67676748" : "#8f8f8f9e";

export const badgeStyle = {
    padding: '3px 12px',
    borderRadius: 4,
    cursor: 'default'
};

export const userTagStyle = {
    backgroundColor: booleanColors.get(false),
    padding: '2px 9px',
    borderRadius: 11,
    height: 23
};

// #rrggbb with an alpha byte
export const withAlpha = (color: string, alphaHex: string) => /^#[0-9a-fA-F]{6}$/.test(color) ? `${color}${alphaHex}` : color;

// left border, faded when not selected, transparent keeps the alignment
export const teamColorBorder = (color?: string, faded?: boolean) => `4px solid ${color ? (faded ? withAlpha(color, "66") : color) : 'transparent'}`;

// stream-wide values plus the given items, the pickers list them all and colors hold across filters
export const syncMetaColorDomains = (handler: TestDataHandler, items: Iterable<{ profile?: string, team?: string, harness?: string }>) => {
    const list = Array.from(items);
    const collect = (key: 'profile' | 'team' | 'harness') => {
        const values = new Map(handler.getAllStreamTestMetaValues(key).map(v => [v.toLowerCase(), v]));
        list.forEach(i => {
            const value = i[key];
            if (value && !values.has(value.toLowerCase())) {
                values.set(value.toLowerCase(), value);
            }
        });
        return Array.from(values.values()).sort((a, b) => a.localeCompare(b));
    };
    profileColors.setDomain(collect('profile'));
    teamColors.setDomain(collect('team'));
    harnessColors.setDomain(collect('harness'));
};

// the Health view owns the domains, so a populated one is never replaced
export const seedMetaColorDomains = (handler: TestDataHandler, items: Iterable<{ profile?: string, team?: string, harness?: string }>) => {
    if ([profileColors, teamColors, harnessColors].every(c => c.getDomain().length === 0)) {
        syncMetaColorDomains(handler, items);
    }
};

export const TeamBadge: React.FC<{ team: string }> = observer(({ team }) => {
    testTeamHandler.subscribeToIndexUpdate();
    const text = teamLabel(team) ?? team;
    return <Stack style={{ ...badgeStyle, paddingLeft: 8, backgroundColor: healthBadgeBackground(), borderLeft: teamColorBorder(testTeamHandler.colorOf(team) ?? teamColors.get(team)) }} horizontalAlign="center" horizontal>
        <Text title={text} style={{ textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap' }}>{text}</Text>
    </Stack>;
});

export const ProfileBadge: React.FC<{ profile: string }> = ({ profile }) => <Stack style={{ ...badgeStyle, backgroundColor: profileColors.get(profile) }} horizontalAlign="center" horizontal>
    <Text title={profile} style={{ textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap' }}>{profile}</Text>
</Stack>;
