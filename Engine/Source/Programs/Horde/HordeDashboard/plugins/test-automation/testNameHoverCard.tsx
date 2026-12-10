// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DirectionalHint, FontIcon, HoverCard, HoverCardType, Spinner, SpinnerSize, Stack, Text } from "@fluentui/react";
import React, { useEffect, useState } from "react";
import { getHordeTheme } from "horde/styles/theme";
import { TestDataHandler, TestNameRef } from "./testData";
import { booleanColors, usersInfoCache } from "./testHealthData";
import { buildTestNameCard } from "./testNameCard";
import { testTeamHandler } from "./testTeam";
import { displayOwners } from "./testOwners";
import { ProfileBadge, seedMetaColorDomains, TeamBadge, userTagStyle } from "./testMetaBadges";

// the body mounts only when the card opens, so nothing is fetched while it is closed
const TestNameCardBody: React.FC<{ test: TestNameRef, handler: TestDataHandler, hint?: string }> = ({ test, handler, hint }) => {
    const [settled, setSettled] = useState(false);

    useEffect(() => {
        let cancelled = false;
        const load = async () => {
            await testTeamHandler.query();
            await handler.queryAudits([test], undefined, true);
            const audit = handler.testAudits.get(test)?.getLatest();
            await usersInfoCache.fetchUsersInfo(displayOwners(audit?.owners, testTeamHandler.ownersOf(audit?.team ?? test.team)) ?? []);
            if (!cancelled) {
                setSettled(true);
            }
        };
        load().catch(() => { if (!cancelled) setSettled(true); });
        return () => { cancelled = true };
    }, [handler, test]);

    const theme = getHordeTheme();
    const records = handler.testAudits.get(test);
    const card = buildTestNameCard(test, records, id => usersInfoCache.getInfo(id)?.name, settled, team => testTeamHandler.ownersOf(team));
    seedMetaColorDomains(handler, [test, card]);
    const ownersIcon = card.owners?.inherited && <FontIcon iconName="Family" style={{ fontSize: 12, marginRight: 4 }} />;
    const hasMeta = !!(card.team || card.harness || card.profile);
    const labelStyle = { width: 55, flexShrink: 0, color: theme.palette.neutralSecondary };

    return <Stack tokens={{ childrenGap: 6 }} style={{ padding: 12, minWidth: 220, maxWidth: 420 }}>
        <Stack>
            <Text style={{ fontFamily: "Horde Open Sans Semibold", wordBreak: "break-word" }}>{test.name}</Text>
            <Text variant="small" style={{ color: theme.palette.neutralSecondary, wordBreak: "break-word" }}>{test.key}</Text>
        </Stack>
        {hasMeta && <Stack horizontal wrap verticalAlign="center" tokens={{ childrenGap: 6 }}>
            {card.profile && <ProfileBadge profile={card.profile} />}
            {card.team && <TeamBadge team={card.team} />}
            {card.harness && <Text>{card.harness}</Text>}
        </Stack>}
        {card.intent && <Stack horizontal tokens={{ childrenGap: 8 }} verticalAlign="start" style={{ margin: '6px -12px 0', padding: '5px 12px', backgroundColor: booleanColors.get(false) }}>
            <Text variant="small" style={labelStyle}>Intent</Text>
            <Text variant="small" style={{ wordBreak: "break-word" }}>{card.intent}</Text>
        </Stack>}
        {card.owners && <Stack horizontal tokens={{ childrenGap: 8 }} verticalAlign="start">
            <Text variant="small" style={labelStyle}>Owners</Text>
            <Stack horizontal wrap tokens={{ childrenGap: 6 }}>
                {"pending" in card.owners
                    ? <Stack style={userTagStyle} horizontal verticalAlign="center">{ownersIcon}<Spinner size={SpinnerSize.xSmall} /></Stack>
                    : card.owners.entries.map(o => <Stack key={o.id} style={userTagStyle} horizontal verticalAlign="center">{ownersIcon}<Text variant="small">{o.name ?? o.id}</Text></Stack>)}
            </Stack>
        </Stack>}
        {hint && <Text variant="small" style={{ color: theme.palette.neutralSecondary }}>{hint}</Text>}
    </Stack>;
};

// the Layer placeholder span lands inside the inline-flex host, not in the caller's gapped Stack
export const TestNameHoverCard: React.FC<{ test?: TestNameRef, handler: TestDataHandler, hint?: string, children: React.ReactNode }> = ({ test, handler, hint, children }) => {
    if (!test) {
        return <>{children}</>;
    }
    const theme = getHordeTheme();
    return <HoverCard
        plainCardProps={{
            onRenderPlainCard: () => <TestNameCardBody key={test.id} test={test} handler={handler} hint={hint} />,
            directionalHint: DirectionalHint.bottomLeftEdge,
            calloutProps: { isBeakVisible: false, styles: { root: { border: `1px solid ${theme.palette.neutralTertiaryAlt}` } } }
        }}
        type={HoverCardType.plain} cardOpenDelay={150} cardDismissDelay={100} sticky={false}
        styles={{ host: { display: "inline-flex" } }}
    >
        {children}
    </HoverCard>;
};
