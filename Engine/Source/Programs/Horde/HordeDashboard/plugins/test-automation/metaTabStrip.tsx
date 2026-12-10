// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { FontIcon, Stack, Text } from "@fluentui/react";
import React from "react";
import dashboard from "horde/backend/Dashboard";
import { getEventStyling } from "./testAutomationEvents";
import { styles } from "./testAutomationCommon";
import { isChipTooTight } from "./metaTabs";

export type MetaTabStripItem = { key: string, selected: boolean, content: React.ReactNode, color?: string, title?: string, className?: string, dimmed?: boolean };

export const MetaTabStrip: React.FC<{ items: MetaTabStripItem[], width?: number, style?: React.CSSProperties, onClick?: (key: string, selected: boolean) => void, onHover?: (key?: string) => void }> = ({ items, width = 20, style, onClick, onHover }) => {

    const eventStyles = getEventStyling();
    const selectedBackground = dashboard.darktheme ? "#1F2223" : "#f3f2f1";

    return <Stack verticalAlign="start" horizontal style={{ paddingTop: 1, ...style }}>
        {items.map(item => <Stack key={`meta-${item.key}`} verticalAlign="start"
            title={item.title}
            style={{ ...(item.selected ? { backgroundColor: selectedBackground } : {}), cursor: onClick ? 'pointer' : 'default', ...(item.dimmed ? { opacity: 0.45 } : {}) }}
            className={[item.selected ? eventStyles.highlighted : undefined, item.className].filter(c => !!c).join(" ")}
            onMouseOver={() => onHover?.(item.key)}
            onMouseLeave={() => onHover?.(undefined)}
            onClick={() => onClick?.(item.key, item.selected)}
        >
            <Stack verticalAlign="start" horizontalAlign="center" style={{ width: width, height: 24, padding: 2, background: item.color }}>
                {item.content}
            </Stack>
        </Stack>)}
    </Stack>;
};

export const MetaValueChip: React.FC<{ value: string, color?: string, barColor?: string, filtered?: boolean, dimmed?: boolean, chevron?: boolean, width?: number, title?: string, onClick?: () => void }> = ({ value, color, barColor, filtered, dimmed, chevron, width, title, onClick }) => {

    const isTooTight = isChipTooTight(value, width);

    return <Stack horizontal>
        <Stack title={title ?? value} style={{
            background: color, cursor: onClick ? 'pointer' : 'default', width,
            ...(dimmed ? { opacity: 0.45 } : {})
        }} onClick={onClick}>
            <Text style={{
                whiteSpace: 'nowrap',
                padding: '0 10px 0 4px',
                position: 'relative',
                height: 18,
                ...(isTooTight ? { width: 'max-content', transform: 'rotate(-35deg)', transformOrigin: '0% 100%' } : {})
            }}>{value.substring(0, 16)}{value.length > 16 && '...'}
                {!!filtered &&
                    <FontIcon iconName="Filter" style={{ fontSize: 8, position: 'absolute', right: 2, top: 2, color: styles.highlightFilter.backgroundColor }} />
                }
            </Text>
            <Stack style={{ background: barColor, height: 3 }}></Stack>
        </Stack>
        {!!chevron &&
            <Stack style={{ background: dashboard.darktheme ? "#ffffff3f" : "#0000003f", paddingBottom: 2 }} verticalAlign="center">
                <FontIcon iconName="ChevronRight" style={{ fontSize: 12, cursor: "default" }} />
            </Stack>
        }
    </Stack>;
};
