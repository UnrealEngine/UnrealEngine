// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DirectionalHint, FontIcon, HoverCard, HoverCardType, IPlainCardProps, Stack, Text } from "@fluentui/react";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { StatusConcentricCircle, catastrophicText, countOf, failuresText, getStatusColors, styles } from "./testAutomationCommon";
import { testIssueColor } from "./testAutomationIssueList";
import { ChipTag, IssueHalf, OverflowChip } from "./testAutomationSummary";
import { failurePercent, outstandingTests } from "./teamStats";
import type { PlatformImpact, TeamIssueCounts, TeamTrend, TrendDelta } from "./teamStats";
import { TestHealth, healthColors, healthStars, ratedHealths } from "./testHealthData";
import { healthBadgeBackground, teamColorBorder } from "./testMetaBadges";

export const MAX_TEAM_PLATFORM_CHIPS = 3;

// percent of the outcome colour in the background of a platform chip that is in the filter
const ACTIVE_PLATFORM_TINT = 65;
// same as a team without results in the sidebar
const DIMMED_TEAM_OPACITY = 0.55;
const ROW_GAP = { childrenGap: 6 };
const ICON_SIZE = 10;
// the size of the circles of the test history graph
const STATUS_CIRCLE_RADIUS = 5;

const frameStyle = (color: string | undefined, dimmed: boolean): React.CSSProperties => ({
    opacity: dimmed ? DIMMED_TEAM_OPACITY : undefined,
    borderLeft: teamColorBorder(color),
    padding: '4px 10px 4px 8px',
    borderRadius: 4,
    backgroundColor: dashboard.darktheme ? "#ffffff0f" : "#0000000a",
    minWidth: 180,
    display: "flex",
    flexDirection: "column"
});

// pinned to the top of the row, the badge beside it is taller
const nameStyle: React.CSSProperties = {
    fontWeight: 600, maxWidth: 220, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap", cursor: "pointer", alignSelf: "flex-start"
};
// at the bottom of the widget, so the rows of a strip line up whatever the height of the name lines
const detailRowStyle: React.CSSProperties = { fontSize: 11, marginTop: "auto" };
const issuesBadgeStyle: React.CSSProperties = { width: 28, borderRadius: 4, overflow: "hidden", userSelect: "none" };
const statusStyle: React.CSSProperties = { cursor: "default", display: "inline-flex", alignItems: "center", gap: 4, whiteSpace: "nowrap" };
const healthBadgeStyle = (): React.CSSProperties => ({
    backgroundColor: healthBadgeBackground(), padding: 3, borderRadius: 4, height: 24, minWidth: 24, boxSizing: "border-box",
    display: "flex", alignItems: "center", justifyContent: "center", gap: 3, fontSize: 11, userSelect: "none", cursor: "default"
});
const platformChipStyle: React.CSSProperties = { position: "relative", display: "inline-block" };
// room for the filter icon in the corner of the chip
const platformChipTagStyle: React.CSSProperties = { paddingRight: 12 };
const filterIconStyle: React.CSSProperties = { fontSize: 8, position: "absolute", right: 2, top: 2, pointerEvents: "none" };
const idleFilterIconStyle: React.CSSProperties = { ...filterIconStyle, opacity: 0.6, overflow: "visible" };
const activeFilterIconStyle: React.CSSProperties = { ...filterIconStyle, color: styles.highlightFilter.backgroundColor };

// The outline of the dashboard's Filter icon, which only exists solid: the funnel of the 16px icon font, stroked instead of filled.
const FILTER_ICON_PATH = "M13.99.99h-12a1.003 1.003 0 00-.71 1.71l4.71 4.71V14a1.003 1.003 0 001.71.71l2-2c.18-.18.29-.43.29-.71V7.41"
    + "L14.7 2.7a1.003 1.003 0 00-.71-1.71z";

const HollowFilterIcon: React.FC = () =>
    <svg data-team-platform-filter="hollow" viewBox="0 0 16 16" width={8} height={8} style={idleFilterIconStyle} aria-hidden="true">
        <path d={FILTER_ICON_PATH} fill="none" stroke="currentColor" strokeWidth={2} strokeLinejoin="round" />
    </svg>;
const trendColumnStyle: React.CSSProperties = { display: "flex", flexDirection: "column" };
const trendLineStyle: React.CSSProperties = { cursor: "default", whiteSpace: "nowrap" };
const trendLabelStyle: React.CSSProperties = { opacity: 0.8, paddingLeft: 3 };
const trendDetailStyle: React.CSSProperties = { opacity: 0.5, paddingLeft: 6 };

type FrameProps = {
    name: string, color?: string, dimmed: boolean, onOpen: () => void, badge?: React.ReactNode, extra?: React.ReactNode, children: React.ReactNode
};

// team name with its badge and extras on the first line, the details below
const TeamWidgetFrame: React.FC<FrameProps> = ({ name, color, dimmed, onOpen, badge, extra, children }) =>
    <div data-team-widget={name} data-dimmed={dimmed ? "true" : "false"} style={frameStyle(color, dimmed)}>
        <Stack grow>
            <Stack horizontal verticalAlign="center" tokens={ROW_GAP}>
                <span role="button" tabIndex={0} data-team-name title="Open team details" style={nameStyle} onClick={onOpen}
                    onKeyDown={(ev) => { if (ev.key === "Enter" || ev.key === " ") { ev.preventDefault(); onOpen(); } }}>{name}</span>
                {badge}
                {extra}
            </Stack>
            <Stack horizontal verticalAlign="center" tokens={ROW_GAP} style={detailRowStyle}>
                {children}
            </Stack>
        </Stack>
    </div>;

type TeamSummaryWidgetProps = {
    name: string, color?: string, hasResults?: boolean, issues: TeamIssueCounts, succeeded: number, failed: number, catastrophic: number,
    platforms: PlatformImpact[], activePlatforms: ReadonlySet<string>, onOpen: () => void, onTogglePlatform: (platform: string) => void
};

// hasResults: false when the team has no result under the current filter, in this stream or at all
export const TeamSummaryWidget: React.FC<TeamSummaryWidgetProps> = (
    { name, color, hasResults = true, issues, succeeded, failed, catastrophic, platforms, activePlatforms, onOpen, onTogglePlatform }) => {
    const statusColors = getStatusColors();
    const failureColor = statusColors.get(StatusColor.Failure)!;
    const unspecifiedColor = statusColors.get(StatusColor.Unspecified)!;

    const outcomeColor = (hasCatastrophic: boolean) => hasCatastrophic ? unspecifiedColor : failureColor;
    const titleOf = (p: PlatformImpact) => [
        p.catastrophic > 0 ? catastrophicText(p.catastrophic) : undefined,
        p.failed > 0 ? failuresText(p.failed) : undefined
    ].filter(s => !!s).join(", ") + "\nClick to toggle the Platform filter";
    // left border as on the test row chips: new or known failures, selected or not
    const cueOf = (cue: PlatformImpact['cue']) => cue ? testIssueColor(cue === 'new') : undefined;
    const restCue = (items: PlatformImpact[]) => cueOf(items.some(p => p.cue === 'new') ? 'new' : items.find(p => !!p.cue)?.cue);
    // a platform of the filter shows by its stronger background only
    const tintOf = (active: boolean) => active ? ACTIVE_PLATFORM_TINT : undefined;

    const shown = platforms.slice(0, MAX_TEAM_PLATFORM_CHIPS);
    const rest = platforms.slice(MAX_TEAM_PLATFORM_CHIPS);
    const restActive = rest.some(p => activePlatforms.has(p.platform));

    const failures = failed + catastrophic;
    const total = succeeded + failures;
    const failing = failures > 0;
    // a team without results has no status to show
    const status = hasResults &&
        <span data-team-status={failing ? "failure" : "success"}
            title={failing ? `${failures} of ${countOf(total, "phase")} failed in the latest results` : "No failure"}
            style={statusStyle}>
            <StatusConcentricCircle succeeded={succeeded} failed={failed} unspecified={catastrophic} radius={STATUS_CIRCLE_RADIUS} />
            {failing &&
                <span data-team-failure-rate style={{ color: failureColor }}>{`${failurePercent(failures, total).toFixed(2)}%`}</span>}
        </span>;

    const issuesBadge = (issues.newCount > 0 || issues.knownCount > 0) &&
        <div data-team-issues title={`Issues:\n${issues.newCount} New\n${issues.knownCount} Known`} style={issuesBadgeStyle}>
            <IssueHalf count={issues.newCount} color={testIssueColor(true)} />
            <IssueHalf count={issues.knownCount} color={testIssueColor(false)} />
        </div>;

    const chips = <>
        {shown.map(p => {
            const active = activePlatforms.has(p.platform);
            return <span key={p.platform} data-team-platform={p.platform} data-active={active ? "true" : "false"} style={platformChipStyle}>
                <ChipTag text={p.platform} outcomeColor={outcomeColor(p.catastrophic > 0)} title={titleOf(p)} cueColor={cueOf(p.cue)}
                    outcomeTint={tintOf(active)} style={platformChipTagStyle} onClick={() => onTogglePlatform(p.platform)} />
                {/* the mark of a filtered value in the phase view, hollow until the platform is in the filter */}
                {active
                    ? <FontIcon data-team-platform-filter="solid" iconName="Filter" style={activeFilterIconStyle} />
                    : <HollowFilterIcon />}
            </span>;
        })}
        {rest.length > 0 &&
            // a selected platform folded in the "+N" chip still shows on it
            <span data-team-more data-active={restActive ? "true" : "false"}>
                <OverflowChip text={`+${rest.length}`} cueColor={restCue(rest)} outcomeColor={outcomeColor(rest.some(p => p.catastrophic > 0))}
                    outcomeTint={tintOf(restActive)}
                    items={rest.map(p => ({
                        key: p.platform, label: p.platform, detail: titleOf(p), cueColor: cueOf(p.cue), outcomeColor: outcomeColor(p.catastrophic > 0),
                        outcomeTint: tintOf(activePlatforms.has(p.platform)), onClick: () => onTogglePlatform(p.platform)
                    }))} />
            </span>}
    </>;

    return <TeamWidgetFrame name={name} color={color} dimmed={!hasResults} onOpen={onOpen}
        badge={issuesBadge} extra={chips}>
        {status}
        {catastrophic > 0 && <span data-team-catastrophic style={{ color: unspecifiedColor }}>{catastrophicText(catastrophic)}</span>}
        {failed > 0 && <span data-team-failed style={{ color: failureColor }}>{failuresText(failed)}</span>}
    </TeamWidgetFrame>;
};

type TrendLineProps = { kind: "previous" | "week", label: string, text: string, delta?: TrendDelta, staleDays?: number };

// one comparison: its sign, what it compares against, the change in failures, and a warning when the results are old
const TrendLine: React.FC<TrendLineProps> = ({ kind, label, text, delta, staleDays }) => {
    if (!delta) {
        return null;
    }
    const statusColors = getStatusColors();
    // unchanged is good news only when nothing fails
    const status = delta.direction === "worse" ? StatusColor.Failure
        : delta.direction === "same" && delta.current > 0 ? StatusColor.Warnings : StatusColor.Success;
    const iconName = delta.direction === "better" ? "CaretSolidUp" : delta.direction === "worse" ? "CaretSolidDown" : "Slider";
    const change = delta.current - delta.reference;
    const stale = staleDays !== undefined ? `Latest results are ${countOf(staleDays, "day")} old` : undefined;
    const title = `${label}: ${countOf(delta.current, "failure")} now, ${delta.reference} before${stale ? `\n${stale}` : ""}`;

    return <div data-team-trend={kind} data-direction={delta.direction} title={title} style={trendLineStyle}>
        <FontIcon iconName={iconName} style={{ color: statusColors.get(status), fontSize: ICON_SIZE }} />
        <span data-trend-label style={trendLabelStyle}>{text}</span>
        {change !== 0 && <span data-trend-detail style={trendDetailStyle}>{`${change > 0 ? "+" : ""}${countOf(change, "failure")}`}</span>}
        {!!stale &&
            <FontIcon data-trend-stale iconName="Warning" title={stale}
                style={{ color: statusColors.get(StatusColor.Warnings), fontSize: 11, paddingLeft: 6 }} />}
    </div>;
};

type TeamHealthWidgetProps = {
    name: string, color?: string, hasResults?: boolean, health?: TestHealth, tests: TeamHealthTest[], trend: TeamTrend, onOpen: () => void
};

// one test of the team, as the health card shows it
export type TeamHealthTest = { name: string, health: TestHealth, failureRate?: number };

const MAX_OUTSTANDING_TESTS = 5;

const cardStyle: React.CSSProperties = { pointerEvents: "none", padding: 10, minWidth: 180, maxWidth: 380 };
const cardGradeStyle = (): React.CSSProperties => ({ padding: 4, borderRadius: 4, backgroundColor: healthBadgeBackground() });
const cardHeadingStyle: React.CSSProperties = { fontWeight: 600 };
const cardSectionStyle: React.CSSProperties = { borderTop: "1px solid rgba(128, 128, 128, 0.5)", paddingTop: 8, marginTop: 3 };
const cardRowStyle: React.CSSProperties = { paddingLeft: 10, fontSize: 11 };

const HealthStars: React.FC<{ health: TestHealth, size: number }> = ({ health, size }) => <>
    {new Array(healthStars.get(health) ?? 0).fill(1).map((_, i) =>
        <FontIcon key={i} iconName="Star" style={{ fontSize: size, color: healthColors.get(health) }} />)}
</>;

// What the health badge of a team stands for, in the layout of the per-test health card of the list:
// the grade, the tests dragging it down, then how many tests sit at each grade.
export const TeamHealthCard: React.FC<{ health?: TestHealth, tests: TeamHealthTest[] }> = ({ health, tests }) => {
    // worst first, like the outstanding tests
    const counts = [...ratedHealths].reverse().map(grade => ({ grade, count: tests.filter(t => t.health === grade).length }))
        .filter(c => c.count > 0);
    const outstanding = outstandingTests(
        tests.map(t => ({ ...t, stars: healthStars.get(t.health) ?? 0 })),
        health ? healthStars.get(health) : undefined,
        healthStars.get(TestHealth.Unstable)!);

    return <Stack style={cardStyle} tokens={{ childrenGap: 5 }}>
        <Stack style={cardGradeStyle()}>
            <Text data-card-health style={{ color: health ? healthColors.get(health) : undefined, fontWeight: 800 }}>{health ?? "N/A"}</Text>
        </Stack>
        {outstanding.length > 0 &&
            <Stack data-outstanding tokens={{ childrenGap: 3 }}>
                <Text style={cardHeadingStyle}>Outstanding</Text>
                {outstanding.slice(0, MAX_OUTSTANDING_TESTS).map((t, i) =>
                    <Stack key={`${i}_${t.name}`} data-outstanding-test={t.name} horizontal verticalAlign="center" style={cardRowStyle}>
                        <Stack grow>&bull; {t.name} &nbsp;</Stack>
                        <Stack horizontal horizontalAlign="end" verticalAlign="center" tokens={{ childrenGap: 6 }}>
                            <Stack horizontal><HealthStars health={t.health} size={9} /></Stack>
                            {t.failureRate !== undefined && <span>{`${t.failureRate}%`}</span>}
                        </Stack>
                    </Stack>)}
                {outstanding.length > MAX_OUTSTANDING_TESTS &&
                    <Text data-outstanding-more style={cardRowStyle}>{`+${outstanding.length - MAX_OUTSTANDING_TESTS} more`}</Text>}
            </Stack>}
        {counts.length > 0 &&
            <Stack tokens={{ childrenGap: 3 }} style={outstanding.length > 0 ? cardSectionStyle : undefined}>
                <Text style={cardHeadingStyle}>Tests</Text>
                {counts.map(({ grade, count }) =>
                    <Stack key={grade} data-health-count={grade} horizontal style={cardRowStyle}>
                        <Stack grow style={{ color: healthColors.get(grade), fontWeight: 600 }}>{grade}&nbsp;</Stack>
                        <Stack data-count horizontalAlign="end">{count}</Stack>
                    </Stack>)}
            </Stack>}
    </Stack>;
};

// hasResults: false when the team has no result under the current filter, in this stream or at all
export const TeamHealthWidget: React.FC<TeamHealthWidgetProps> = ({ name, color, hasResults = true, health, tests, trend, onOpen }) => {
    const cardProps: IPlainCardProps = {
        onRenderPlainCard: () => <TeamHealthCard health={health} tests={tests} />,
        directionalHint: DirectionalHint.rightCenter,
        calloutProps: { isBeakVisible: true }
    };

    // a team without results has no health to show
    const badge = hasResults &&
        <HoverCard plainCardProps={cardProps} type={HoverCardType.plain} cardOpenDelay={20} sticky={false}>
            <div data-team-health={health ?? "N/A"} style={healthBadgeStyle()}>
                {health ? <HealthStars health={health} size={11} /> : "N/A"}
            </div>
        </HoverCard>;

    return <TeamWidgetFrame name={name} color={color} dimmed={!hasResults} onOpen={onOpen} badge={badge}>
        <div style={trendColumnStyle}>
            {/* the previous run says nothing about today when the newest result is old */}
            <TrendLine kind="previous" label="Previous run" text="vs prev run" delta={trend.previous} staleDays={trend.staleDays} />
            <TrendLine kind="week" label="A week ago" text="vs prev week" delta={trend.weekAgo} />
        </div>
    </TeamWidgetFrame>;
};
