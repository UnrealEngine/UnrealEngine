// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import {
    DefaultButton,
    DetailsList,
    DetailsListLayoutMode,
    IColumn,
    IDetailsListProps,
    Link,
    MessageBar,
    MessageBarType,
    Pivot,
    PivotItem,
    ScrollablePane,
    ScrollbarVisibility,
    SelectionMode,
    Spinner,
    SpinnerSize,
    Stack,
    Sticky,
    StickyPositionType,
    Text,
    TooltipHost
} from "@fluentui/react";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { AuthMethod } from "horde/backend/Api";
import dashboard from "horde/backend/Dashboard";
import { Breadcrumbs } from "horde/components/Breadcrumbs";
import { TopNav } from "horde/components/TopNav";
import { useWindowSize } from "horde/base/utilities/hooks";
import { getShortNiceTime } from "horde/base/utilities/timeUtils";
import { getHordeStyling } from "horde/styles/Styles";
import { getHordeTheme } from "horde/styles/theme";
import {
    DatabaseConsumerSummary,
    DatabaseQuerySummary,
    DatabaseSlowOperation,
    getDatabaseConsumers,
    getDatabaseQueries,
    getDatabaseSlowOps
} from "../api";

type TimeRange = "24h" | "7d" | "30d";

const rangeHours: Record<TimeRange, number> = { "24h": 24, "7d": 24 * 7, "30d": 24 * 30 };

// Top-N shown in each table; the overall-queries fetch pulls more rows so the
// client-side grouping across users has material to work with. The consumer chart
// summarizes a smaller slice so the section stays compact.
const displayCount = 20;
const chartCount = 10;
const overallFetchCount = 200;

/** One REST route / DB query pairing aggregated across users, with its heaviest caller. */
type OverallQueryRow = {
    key: string;
    method: string;
    route: string;
    collection: string;
    command: string;
    opCount: number;
    totalDurationMs: number;
    maxDurationMs: number;
    topCaller: string;
};

/** Active sort for one table: the item property to compare and the direction. */
type SortState = {
    key: string;
    desc: boolean;
};

// Generic client-side sort over the current page of rows. Numbers compare numerically,
// everything else as strings — ISO timestamps therefore sort chronologically.
const sortItems = <T,>(items: T[], sort: SortState): T[] => {
    return [...items].sort((a, b) => {
        const av = (a as Record<string, unknown>)[sort.key];
        const bv = (b as Record<string, unknown>)[sort.key];
        const c = (typeof av === 'number' && typeof bv === 'number') ? av - bv : String(av ?? '').localeCompare(String(bv ?? ''));
        return sort.desc ? -c : c;
    });
};

const formatDuration = (ms: number) => {
    if (ms >= 60 * 60 * 1000) {
        return `${(ms / (60 * 60 * 1000)).toFixed(1)}h`;
    }
    if (ms >= 60 * 1000) {
        return `${(ms / (60 * 1000)).toFixed(1)}m`;
    }
    if (ms >= 1000) {
        return `${(ms / 1000).toFixed(2)}s`;
    }
    return `${Math.round(ms)}ms`;
};

// Placeholder the server records once an instance reaches its limit on distinct aggregation keys in an
// interval (DatabaseOperationsTelemetry.OverflowLabel). As a route it stands in for a caller's operations
// past the limit; as a user, for operations past the per-user limit too, which carry no attribution.
const overflowLabel = "(overflow)";
const overflowUserTitle = "Operations the server could not attribute to a user: it reached its limit on distinct user, route, collection and command combinations for the interval";
const overflowRouteTitle = "Operations past the server's limit on distinct route, collection and command combinations for the interval; only the caller was recorded";

const userTitle = (user: string) => {
    return user === overflowLabel ? overflowUserTitle : user;
};

// Background work carries no route; show the source column as the user alone. Overflow rows carry no
// method, so the placeholder stands alone too.
const formatSource = (method: string, route: string) => {
    if (route === overflowLabel) {
        return overflowLabel;
    }
    return route ? `${method} ${route}` : "—";
};

const sourceTitle = (route: string) => {
    return route === overflowLabel ? overflowRouteTitle : undefined;
};

// ClickHouse DateTime64 columns serialize without a timezone suffix; the instants are UTC, so
// append one before parsing or the browser reads them as local time
const parseUtc = (value: string) => {
    return new Date(value.endsWith("Z") || value.includes("+") ? value : value + "Z");
};

// Single-line cell with ellipsis on overflow and the full value, or an explicit title, as a native tooltip
const cell = (text: string, mono?: boolean, title?: string) => {
    return <Text variant="small" block nowrap title={title ?? text} style={mono ? { fontFamily: 'monospace' } : undefined}>{text}</Text>;
};

/**
 * Admin-only view over the database telemetry tables: who drives database load, through
 * which REST routes, onto which collections — and the slowest individual operations.
 * Data comes from the structured analytics backend (ClickHouse), fed by the server's
 * database maintenance diagnostics.
 */
export const DatabaseInsightsView: React.FC = () => {
    const { hordeClasses, modeColors } = getHordeStyling();
    const theme = getHordeTheme();

    // Same centered 1440px column the server status page uses, so the content aligns
    // with the breadcrumb header
    const windowSize = useWindowSize();
    const vw = Math.max(document.documentElement.clientWidth, window.innerWidth || 0);
    const centerAlign = vw / 2 - 720;
    const windowKey = `windowsize_view_${windowSize.width}_${windowSize.height}`;

    const [range, setRange] = useState<TimeRange>("24h");
    const [consumers, setConsumers] = useState<DatabaseConsumerSummary[]>([]);
    const [overallQueries, setOverallQueries] = useState<DatabaseQuerySummary[]>([]);
    const [slowOps, setSlowOps] = useState<DatabaseSlowOperation[]>([]);
    const [selectedUser, setSelectedUser] = useState<string | undefined>(undefined);
    const [hoveredUser, setHoveredUser] = useState<string | undefined>(undefined);
    const [userQueries, setUserQueries] = useState<DatabaseQuerySummary[]>([]);
    const [queryTab, setQueryTab] = useState<"cost" | "slowest">("cost");
    const [loading, setLoading] = useState<boolean>(true);
    const [error, setError] = useState<string | null>(null);
    const [forbidden, setForbidden] = useState<boolean>(false);

    const [consumerSort, setConsumerSort] = useState<SortState>({ key: 'totalDurationMs', desc: true });
    const [userSort, setUserSort] = useState<SortState>({ key: 'totalDurationMs', desc: true });
    const [overallSort, setOverallSort] = useState<SortState>({ key: 'totalDurationMs', desc: true });
    const [slowSort, setSlowSort] = useState<SortState>({ key: 'durationMs', desc: true });

    const minDate = useCallback((r: TimeRange) => {
        return new Date(Date.now() - rangeHours[r] * 60 * 60 * 1000).toISOString();
    }, []);

    // Guards against a slower response for a previous range landing after a newer one
    const fetchIdRef = useRef(0);

    const refresh = useCallback(async (r: TimeRange) => {
        // The endpoints require the admin claim; the fetch layer surfaces a 403 as a global error
        // with no status on the rejection, so gate on the dashboard's admin state up front instead.
        // Anonymous auth grants every request the admin claim server-side, so it passes too.
        if (!dashboard.hordeGenericAdmin && dashboard.authMethod !== AuthMethod.Anonymous) {
            setForbidden(true);
            setLoading(false);
            return;
        }
        const fetchId = ++fetchIdRef.current;
        setLoading(true);
        setError(null);
        setForbidden(false);
        try {
            const min = minDate(r);
            const [consumerData, queryData, slowOpData] = await Promise.all([
                getDatabaseConsumers(min, undefined, displayCount),
                getDatabaseQueries(min, undefined, undefined, overallFetchCount),
                getDatabaseSlowOps(min, undefined, displayCount)
            ]);
            if (fetchId !== fetchIdRef.current) {
                return;
            }
            setConsumers(consumerData);
            setOverallQueries(queryData);
            setSlowOps(slowOpData);
        } catch (e) {
            if (fetchId === fetchIdRef.current) {
                setError(`Failed to load database insights: ${(e as Error)?.message ?? String(e)}`);
            }
        } finally {
            if (fetchId === fetchIdRef.current) {
                setLoading(false);
            }
        }
    }, [minDate]);

    useEffect(() => {
        refresh(range);
    }, [refresh, range]);

    // Per-user drill-down: fetched separately so selecting a user doesn't reload the page-level tables
    useEffect(() => {
        if (!selectedUser) {
            setUserQueries([]);
            return;
        }
        let stale = false;
        getDatabaseQueries(minDate(range), undefined, selectedUser, displayCount)
            .then(data => { if (!stale) { setUserQueries(data); } })
            .catch(() => { if (!stale) { setUserQueries([]); } });
        return () => { stale = true; };
    }, [selectedUser, range, minDate]);

    // Group the per-user rows by (method, route, collection, command) to get the overall
    // top queries, keeping the caller that contributed the most time to each pairing
    const overallRows: OverallQueryRow[] = useMemo(() => {
        const groups = new Map<string, OverallQueryRow & { callers: Map<string, number> }>();
        overallQueries.forEach(q => {
            const key = `${q.method}|${q.route}|${q.collection}|${q.command}`;
            let group = groups.get(key);
            if (!group) {
                group = { key: key, method: q.method, route: q.route, collection: q.collection, command: q.command, opCount: 0, totalDurationMs: 0, maxDurationMs: 0, topCaller: "", callers: new Map() };
                groups.set(key, group);
            }
            group.opCount += q.opCount;
            group.totalDurationMs += q.totalDurationMs;
            group.maxDurationMs = Math.max(group.maxDurationMs, q.maxDurationMs);
            group.callers.set(q.user, (group.callers.get(q.user) ?? 0) + q.totalDurationMs);
        });
        const rows = Array.from(groups.values());
        rows.forEach(row => {
            let best = "";
            let bestMs = -1;
            row.callers.forEach((ms, user) => {
                if (ms > bestMs) {
                    best = user;
                    bestMs = ms;
                }
            });
            row.topCaller = best;
        });
        rows.sort((a, b) => b.totalDurationMs - a.totalDurationMs);
        return rows.slice(0, displayCount);
    }, [overallQueries]);

    // Decorates columns that declare a fieldName with sort indicators and a header click
    // handler. First click on a numeric column sorts descending (biggest first); a repeat
    // click flips the direction. Columns without a fieldName stay unsortable.
    const sortable = (columns: IColumn[], sort: SortState, setSort: (s: SortState) => void): IColumn[] => {
        return columns.map(column => {
            const field = column.fieldName;
            if (!field) {
                return column;
            }
            return {
                ...column,
                isSorted: sort.key === field,
                isSortedDescending: sort.key === field && sort.desc,
                onColumnClick: () => setSort({ key: field, desc: sort.key === field ? !sort.desc : column.data === 'numeric' })
            };
        });
    };

    const consumerColumns: IColumn[] = sortable([
        {
            key: 'user', name: 'User', fieldName: 'user', minWidth: 260, maxWidth: 260, isResizable: true, onRender: (item: DatabaseConsumerSummary) => {
                return <Link title={userTitle(item.user)} styles={{ root: { fontSize: 12, fontWeight: item.user === selectedUser ? 600 : 400, display: 'block', maxWidth: '100%', overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' } }}
                    onClick={() => setSelectedUser(item.user === selectedUser ? undefined : item.user)}>{item.user}</Link>;
            }
        },
        { key: 'ops', name: 'Ops', fieldName: 'opCount', data: 'numeric', minWidth: 90, maxWidth: 90, onRender: (item: DatabaseConsumerSummary) => cell(item.opCount.toLocaleString()) },
        { key: 'total', name: 'Total Time', fieldName: 'totalDurationMs', data: 'numeric', minWidth: 90, maxWidth: 90, onRender: (item: DatabaseConsumerSummary) => cell(formatDuration(item.totalDurationMs)) },
        { key: 'worst', name: 'Worst Op', fieldName: 'maxDurationMs', data: 'numeric', minWidth: 90, maxWidth: 90, onRender: (item: DatabaseConsumerSummary) => cell(formatDuration(item.maxDurationMs)) },
        { key: 'routes', name: 'Routes', fieldName: 'numRoutes', data: 'numeric', minWidth: 70, maxWidth: 70, onRender: (item: DatabaseConsumerSummary) => cell(item.numRoutes.toLocaleString()) },
        { key: 'collections', name: 'Collections', fieldName: 'numCollections', data: 'numeric', minWidth: 90, maxWidth: 90, onRender: (item: DatabaseConsumerSummary) => cell(item.numCollections.toLocaleString()) }
    ], consumerSort, setConsumerSort);

    const queryColumns = (includeUser: boolean, sort: SortState, setSort: (s: SortState) => void): IColumn[] => {
        const columns: IColumn[] = [];
        if (includeUser) {
            columns.push({ key: 'caller', name: 'Top Caller', fieldName: 'topCaller', minWidth: 160, maxWidth: 220, isResizable: true, onRender: (item: OverallQueryRow) => cell(item.topCaller) });
        }
        columns.push(
            { key: 'source', name: 'REST Route', fieldName: 'route', minWidth: 280, maxWidth: 420, isResizable: true, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(formatSource(item.method, item.route), false, sourceTitle(item.route)) },
            { key: 'collection', name: 'Collection', fieldName: 'collection', minWidth: 160, maxWidth: 220, isResizable: true, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(item.collection) },
            { key: 'command', name: 'Command', fieldName: 'command', minWidth: 90, maxWidth: 110, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(item.command) },
            { key: 'ops', name: 'Ops', fieldName: 'opCount', data: 'numeric', minWidth: 90, maxWidth: 110, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(item.opCount.toLocaleString()) },
            { key: 'total', name: 'Total Time', fieldName: 'totalDurationMs', data: 'numeric', minWidth: 90, maxWidth: 110, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(formatDuration(item.totalDurationMs)) },
            { key: 'worst', name: 'Worst Op', fieldName: 'maxDurationMs', data: 'numeric', minWidth: 90, maxWidth: 110, onRender: (item: DatabaseQuerySummary | OverallQueryRow) => cell(formatDuration(item.maxDurationMs)) }
        );
        return sortable(columns, sort, setSort);
    };

    const slowOpColumns: IColumn[] = sortable([
        { key: 'time', name: 'Completed', fieldName: 'completedAt', data: 'numeric', minWidth: 140, maxWidth: 160, onRender: (item: DatabaseSlowOperation) => cell(getShortNiceTime(parseUtc(item.completedAt), true, true, true)) },
        { key: 'duration', name: 'Duration', fieldName: 'durationMs', data: 'numeric', minWidth: 80, maxWidth: 100, onRender: (item: DatabaseSlowOperation) => cell(formatDuration(item.durationMs)) },
        { key: 'command', name: 'Command', fieldName: 'command', minWidth: 90, maxWidth: 110, onRender: (item: DatabaseSlowOperation) => cell(item.command) },
        { key: 'collection', name: 'Collection', fieldName: 'collection', minWidth: 160, maxWidth: 220, isResizable: true, onRender: (item: DatabaseSlowOperation) => cell(item.collection) },
        { key: 'user', name: 'User', fieldName: 'user', minWidth: 160, maxWidth: 220, isResizable: true, onRender: (item: DatabaseSlowOperation) => cell(item.user) },
        { key: 'source', name: 'REST Route', fieldName: 'route', minWidth: 240, maxWidth: 380, isResizable: true, onRender: (item: DatabaseSlowOperation) => cell(formatSource(item.method, item.route)) },
        { key: 'trace', name: 'Trace', minWidth: 130, maxWidth: 150, onRender: (item: DatabaseSlowOperation) => item.traceId ? cell(item.traceId, true) : null }
    ], slowSort, setSlowSort);

    const sortedConsumers = useMemo(() => sortItems(consumers, consumerSort), [consumers, consumerSort]);
    const sortedUserQueries = useMemo(() => sortItems(userQueries, userSort), [userQueries, userSort]);
    const sortedOverallRows = useMemo(() => sortItems(overallRows, overallSort), [overallRows, overallSort]);
    const sortedSlowOps = useMemo(() => sortItems(slowOps, slowSort), [slowOps, slowSort]);

    const rangeLabel = { "24h": "last 24 hours", "7d": "last 7 days", "30d": "last 30 days" }[range];

    const section = (title: string, content: JSX.Element, subtitle?: string) => {
        return <Stack className={hordeClasses.raised} tokens={{ childrenGap: 10 }} styles={{ root: { minWidth: 0 } }}>
            <Stack horizontal verticalAlign="baseline" tokens={{ childrenGap: 12 }}>
                <Text variant="mediumPlus" block nowrap title={title} style={{ fontWeight: 600 }}>{title}</Text>
                {!!subtitle && <Text variant="small" style={{ opacity: 0.55 }}>{subtitle}</Text>}
            </Stack>
            {content}
        </Stack>;
    };

    const table = <T,>(items: T[], columns: IColumn[], emptyText: string, onRenderRow?: IDetailsListProps['onRenderRow'], maxHeight?: number, fixedColumns?: boolean) => {
        if (!items.length) {
            return <Text variant="small" style={{ opacity: 0.65 }}>{emptyText}</Text>;
        }
        const list = <DetailsList
            items={items}
            columns={columns}
            selectionMode={SelectionMode.none}
            layoutMode={fixedColumns ? DetailsListLayoutMode.fixedColumns : DetailsListLayoutMode.justified}
            compact={true}
            onRenderRow={onRenderRow}
            onRenderDetailsHeader={maxHeight ? ((props, defaultRender) => (props && defaultRender)
                ? <Sticky stickyPosition={StickyPositionType.Header} stickyBackgroundColor={theme.horde.contentBackground}>{defaultRender(props)}</Sticky>
                : null) : undefined}
        />;
        if (maxHeight) {
            // Long lists scroll inside a fixed viewport with the header pinned; ScrollablePane needs
            // an explicitly sized, positioned container
            const height = Math.min(maxHeight, 44 + items.length * 32);
            return <div style={{ position: 'relative', height: height }}>
                <ScrollablePane scrollbarVisibility={ScrollbarVisibility.auto}>
                    {list}
                </ScrollablePane>
            </div>;
        }
        // The wrapper scrolls horizontally when the columns exceed the card width
        return <div style={{ overflowX: 'auto' }}>
            {list}
        </div>;
    };

    // Hovering a bar highlights the matching table row and vice versa; bars and rows are matched
    // by user, so the linkage holds however the table is sorted.
    const highlightRow: IDetailsListProps['onRenderRow'] = (props, defaultRender) => {
        if (!props || !defaultRender) {
            return null;
        }
        const user = (props.item as DatabaseConsumerSummary).user;
        return defaultRender({
            ...props,
            styles: { root: { backgroundColor: user === hoveredUser ? theme.palette.neutralQuaternaryAlt : undefined } },
            onMouseEnter: () => setHoveredUser(user),
            onMouseLeave: () => setHoveredUser(undefined)
        } as typeof props);
    };

    // Ranked horizontal bars summarizing the heaviest consumers by total operation time, always
    // ordered by that measure regardless of how the list is sorted. The horizontal form keeps long
    // account names readable and stays legible when one caller dominates the total. Single measure,
    // single hue; the exact value sits at the end of each row. Hovering a bar highlights the user's
    // list row (and vice versa); clicking a bar selects the user like clicking their name.
    const chartConsumers = useMemo(() => [...consumers].sort((a, b) => b.totalDurationMs - a.totalDurationMs).slice(0, chartCount), [consumers]);

    const consumerChart = () => {
        if (!chartConsumers.length) {
            return null;
        }
        const maxTotal = Math.max(...chartConsumers.map(c => c.totalDurationMs), 1);
        const barColor = theme.semanticColors.link;
        return <Stack tokens={{ childrenGap: 4 }}>
            {chartConsumers.map(c => {
                const pct = Math.max(0.5, (c.totalDurationMs / maxTotal) * 100);
                const hovered = hoveredUser === c.user;
                const selected = selectedUser === c.user;
                return <TooltipHost key={c.user} content={`${userTitle(c.user)} — ${formatDuration(c.totalDurationMs)} total, ${c.opCount.toLocaleString()} ops, worst ${formatDuration(c.maxDurationMs)}`}>
                    <div style={{ display: 'flex', alignItems: 'center', gap: 10, height: 22, cursor: 'pointer', backgroundColor: (hovered || selected) ? theme.palette.neutralQuaternaryAlt : undefined }}
                        onMouseEnter={() => setHoveredUser(c.user)}
                        onMouseLeave={() => setHoveredUser(undefined)}
                        onClick={() => setSelectedUser(c.user === selectedUser ? undefined : c.user)}>
                        <Text variant="small" block nowrap title={userTitle(c.user)}
                            style={{ width: 190, minWidth: 190, textAlign: 'right', opacity: (hovered || selected) ? 1.0 : 0.8 }}>{c.user}</Text>
                        <div style={{ flex: 1, height: 14, borderLeft: `1px solid ${theme.palette.neutralQuaternaryAlt}` }}>
                            <div style={{ width: `${pct}%`, height: 14, backgroundColor: barColor,
                                opacity: (hovered || selected) ? 1.0 : 0.7,
                                filter: selected ? 'brightness(1.3)' : undefined,
                                boxShadow: selected ? `0 0 0 1px ${theme.semanticColors.bodyText}` : undefined }} />
                        </div>
                        <Text variant="small" style={{ width: 52, minWidth: 52, opacity: (hovered || selected) ? 0.9 : 0.65 }}>{formatDuration(c.totalDurationMs)}</Text>
                    </div>
                </TooltipHost>;
            })}
        </Stack>;
    };

    return (
        <Stack className={hordeClasses.horde}>
            <TopNav />
            <Breadcrumbs items={[{ text: 'Status', link: '/serverstatus' }, { text: 'Database Insights' }]} />
            <Stack styles={{ root: { width: "100%", backgroundColor: modeColors.background } }}>
                <Stack style={{ position: "relative", width: "100%", height: 'calc(100vh - 148px)' }}>
                    <div style={{ overflowX: "auto", overflowY: "auto" }}>
                        <Stack horizontal style={{ paddingTop: 30, paddingBottom: 48 }}>
                            <Stack key={windowKey} style={{ paddingLeft: centerAlign }} />
                            <Stack style={{ width: 1440 }} tokens={{ childrenGap: 16 }}>
                                <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 16 }}>
                                    <Stack.Item grow>
                                        <span />
                                    </Stack.Item>
                                    <Pivot selectedKey={range} headersOnly={true} onLinkClick={(item) => { if (item?.props.itemKey) { setRange(item.props.itemKey as TimeRange); } }}>
                                        <PivotItem headerText="24 Hours" itemKey="24h" />
                                        <PivotItem headerText="7 Days" itemKey="7d" />
                                        <PivotItem headerText="30 Days" itemKey="30d" />
                                    </Pivot>
                                    <DefaultButton text="Refresh" iconProps={{ iconName: 'Refresh' }} onClick={() => refresh(range)} />
                                </Stack>

                                {forbidden && (
                                    <MessageBar messageBarType={MessageBarType.blocked}>
                                        Database insights require administrator access.
                                    </MessageBar>
                                )}

                                {error && (
                                    <MessageBar messageBarType={MessageBarType.error}>
                                        {error}
                                    </MessageBar>
                                )}

                                {loading && (
                                    <Spinner size={SpinnerSize.large} styles={{ root: { paddingTop: 16 } }} />
                                )}

                                {!loading && !forbidden && !error && (
                                    <Stack tokens={{ childrenGap: 16 }}>
                                        {section("Top Consumers", <Stack horizontal tokens={{ childrenGap: 48 }}>
                                            {!!chartConsumers.length && <Stack.Item styles={{ root: { width: 470, minWidth: 470 } }}>
                                                <div style={{ height: 43 }} />
                                                {consumerChart()}
                                            </Stack.Item>}
                                            <Stack.Item grow styles={{ root: { minWidth: 0 } }}>
                                                {table(sortedConsumers, consumerColumns, "No database operations recorded in this window.", highlightRow, 330, true)}
                                            </Stack.Item>
                                        </Stack>, `chart: top ${chartCount} · list: top ${displayCount} by total database time · ${rangeLabel}`)}
                                        {!!selectedUser && section(`${selectedUser} — Top Queries`, table(sortedUserQueries, queryColumns(false, userSort, setUserSort), "No queries recorded for this user in this window."),
                                            `top ${displayCount} route and query pairings for this caller · ${rangeLabel}`)}
                                        {section("Top Queries", <Stack tokens={{ childrenGap: 4 }}>
                                            <Pivot selectedKey={queryTab} headersOnly={true} onLinkClick={(item) => { if (item?.props.itemKey) { setQueryTab(item.props.itemKey as "cost" | "slowest"); } }}>
                                                <PivotItem headerText="By Total Cost" itemKey="cost" />
                                                <PivotItem headerText="Slowest Individual" itemKey="slowest" />
                                            </Pivot>
                                            {queryTab === "cost"
                                                ? table(sortedOverallRows, queryColumns(true, overallSort, setOverallSort), "No database operations recorded in this window.")
                                                : table(sortedSlowOps, slowOpColumns, "No slow operations recorded in this window.")}
                                        </Stack>, `top ${displayCount} · ${rangeLabel}`)}
                                    </Stack>
                                )}
                            </Stack>
                        </Stack>
                    </div>
                </Stack>
            </Stack>
        </Stack>
    );
};
