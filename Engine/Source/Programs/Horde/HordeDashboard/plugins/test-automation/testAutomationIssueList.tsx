// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Callout, Checkbox, CommandBarButton, DefaultButton, DetailsList, DetailsListLayoutMode, Dialog, DialogFooter, DialogType, DirectionalHint, FontIcon, HoverCard, HoverCardType, IColumn, IButtonStyles, IconButton, IContextualMenuProps, IDetailsHeaderProps, IDetailsRowProps, IPage, IPickerItemProps, IPlainCardProps, IRenderFunction, ITag, Label, Link, List, MessageBar, MessageBarType, Modal, Pivot, PivotItem, PrimaryButton, ScrollablePane, ScrollToMode, SearchBox, Selection, SelectionMode, Spinner, SpinnerSize, Stack, Sticky, StickyPositionType, TagPicker, Text, TextField, TooltipHost } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { MetadataRef, TestDataHandler, TestMetaStatus } from "./testData";
import { MapSet, TestIssue, TestIssueProxy, TestIssueType, testIssueHandler } from "./testIssue";
import { TestPhaseOutcome } from "./api";
import { TrackerFocus } from "./testAutomationTracker";
import { handleLinkClick } from "./testAutomationLinks";
import backend from "horde/backend";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { getPhaseOutcomeColor, getStatusColors, getStyles, TestPhaseOutcomeResult } from "./testAutomationCommon";
import { StoreKey, userStorage } from "./testAutomationUserStorage";
import { projectStore } from "horde/backend/ProjectStore";
import { CreateExternalIssueResponse, GetExternalIssueProjectResponse, StreamData } from "horde/backend/Api";
import { Markdown } from "horde/base/components/Markdown";
import { getHordeTheme } from "horde/styles/theme";
import { getHordeStyling } from "horde/styles/Styles";
import { msecToElapsed } from "horde/base/utilities/timeUtils";
import { TestIssueContext, issueStyles, getCustomClasses, issueListHeaderHeight, maxDays, testIssueRefreshTime, issueFilterDefs, IssueFilterDef } from "./testAutomationIssueContext";
import { settlePending } from "./issuePins";
import { planIssueRowClick } from "./issueRowClick";

export const onRenderDetailsHeader: IRenderFunction<IDetailsHeaderProps> = (props, defaultRender) => {
    if (!props || !defaultRender) {
        return null;
    }
    return (
        <Sticky stickyPosition={StickyPositionType.Header}>
            {defaultRender({ ...props, styles: { root: { paddingTop: 1 } } })}
        </Sticky>
    );
}

// Find the nearest scrollable ancestor of `from` (up to and including `boundary`). Avoids depending on
// Fluent's internal ScrollablePane class names, which aren't exposed through its public ref interface.
const findScrollableAncestor = (from: HTMLElement, boundary: HTMLElement): HTMLElement | null => {
    let el: HTMLElement | null = from.parentElement;
    while (el) {
        const overflowY = getComputedStyle(el).overflowY;
        if ((overflowY === 'auto' || overflowY === 'scroll') && el.scrollHeight > el.clientHeight) {
            return el;
        }
        if (el === boundary) break;
        el = el.parentElement;
    }
    return null;
};

export const onRenderRowFactory = <T extends { key?: string | number } = TestIssueType>(
    isSelected: (item: T) => boolean,
    onClick?: (item?: T) => void,
    registerRow?: (key: string, el: HTMLElement | null) => void
) => {
    const onRenderRow: IRenderFunction<IDetailsRowProps> = (props, defaultRender) => {
        if (!props || !defaultRender) {
            return null;
        }
        const item = props.item as T;
        const isAlt = props.itemIndex % 2 === 0;
        const theme = getHordeTheme();
        const highlightColor = isAlt? theme.palette.neutralLighter:theme.palette.themeLight;
        return (
            <div ref={(el) => { registerRow?.(item.key as string, el); }}>
                <Stack className={getStyles().selectableRows} onClick={(ev: React.MouseEvent) => {
                    const el = ev.target as HTMLElement;
                    const plan = planIssueRowClick({
                        onCheckbox: !!el.closest('[data-selection-toggle="true"]'),
                        selected: isSelected(item),
                        modifier: ev.shiftKey || ev.ctrlKey || ev.metaKey
                    });
                    // SelectionZone would collapse the selection to this row
                    if (plan.keepSelection) ev.stopPropagation();
                    if (plan.openDetails) onClick?.(item);
                }} styles={{
                    root: {
                        marginBottom: 6,
                        borderLeft: `3px solid ${highlightColor}`,
                        borderRadius: 3,
                        cursor: 'pointer',
                        selectors: {
                            '.ms-DetailsRow-cell, .ms-DetailsRow-cell *': { cursor: 'pointer !important' },
                            ':has(.is-selected)' : {borderLeft: `3px solid ${theme.palette.neutralDark}`}
                        }
                    }
                }}>
                    {defaultRender(props)}
                </Stack>
            </div>
        );
    }

    return onRenderRow;
}

// Select + focus rows in the list, then open the first in the detail panel.
export type NavigateToIssueFn = (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void;

// pulse state, elapsed since last update, click to refresh
const TestIssueRefreshIndicator: React.FC<{ statusContext: TestIssueContext }> = observer(({ statusContext }) => {
    const [, setTick] = useState<number>(0);
    const [hovered, setHovered] = useState<boolean>(false);

    // isKnownIssuesLoaded is not observable, so track updated or the spinner never clears
    statusContext.subscribeUpdate();

    // this panel only, the handler wide query flags cover the whole page and would spin on unrelated work
    const busy = statusContext.refreshing || !statusContext.isKnownIssuesLoaded || testIssueHandler.queryPhaseOutcomesLoading;
    const showElapsed = hovered && !busy;

    // re-render each second to move the elapsed time, only while it shows
    useEffect(() => {
        if (!showElapsed) return;
        const tickId = setInterval(() => setTick(t => t + 1), 1000);
        return () => clearInterval(tickId);
    }, [showElapsed]);

    const theme = getHordeTheme();
    const paused = statusContext.isRefreshPaused;
    const rate = useMemo(() => msecToElapsed(testIssueRefreshTime, true, true), []);
    const elapsed = Math.max(0, Math.round((Date.now() - statusContext.lastRefreshDate.getTime())));

    return <TooltipHost content={`Refresh rate: ${rate} - Click to refresh`} directionalHint={DirectionalHint.bottomRightEdge}>
                <Stack horizontal verticalAlign="center" tokens={{childrenGap: 6}}
                    style={{
                        border: `1px solid ${theme.palette.neutralQuaternary}`,
                        borderRadius: 12,
                        padding: '3px 10px',
                        cursor: busy? 'wait' : 'pointer',
                        userSelect: 'none',
                        backgroundColor: theme.palette.neutralLighter
                    }}
                    onClick={busy? undefined : () => statusContext.requestRefresh()}
                    onMouseEnter={() => setHovered(true)}
                    onMouseLeave={() => setHovered(false)}>
                    {!busy &&
                        <FontIcon
                            iconName={paused? "CirclePause" : "SyncStatusSolid"}
                            style={{ fontSize: 14, color: paused? theme.palette.neutralTertiary : getStatusColors().get(StatusColor.Success) }} />
                    }
                    {busy && <Spinner size={SpinnerSize.xSmall} />}
                    <Text style={{ fontSize: 9, color: theme.palette.neutralPrimary }}>{paused? "Paused" : busy? "Refreshing" : "Updated"}</Text>
                    {showElapsed &&
                        <Text style={{ fontSize: 9, textAlign: 'right', color: theme.palette.neutralSecondary }}>{msecToElapsed(elapsed, true, true)} ago</Text>
                    }
                </Stack>
            </TooltipHost>
});

type FilterTag = ITag & { title?: string };

const onRenderFilterSuggestionsItem = (item: FilterTag) => {
    return <Stack style={{height: 24, padding: 4}}>
                <Text title={item.title ?? item.name} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 300, fontSize: 12}}>{item.name}</Text>
            </Stack>
}

const onRenderFilterItem = (props: IPickerItemProps<FilterTag>) => {
    const item = props.item;
    return <Stack style={{ marginTop: 2, marginLeft: 3 }} key={`issue_filter_item_${item.key}`}>
                <PrimaryButton
                    iconProps={{ iconName: "Cancel", styles: { root: { fontSize: 12, margin: 0, padding: 0 } } }}
                    styles={{label: { textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', minWidth: 0, maxWidth: 150, margin: 0, paddingLeft: 3 }}}
                    style={{ padding: 2, paddingLeft: 5, paddingRight: 5, fontSize: 12, height: "unset" }}
                    text={item.name}
                    title={item.title ?? item.name}
                    onClick={props.onRemoveItem} />
            </Stack>;
}

const getTextFromFilterTag = (item: ITag) => item.name;

const IssueMultiSelectFilter: React.FC<{ def: IssueFilterDef, statusContext: TestIssueContext, values: string[] }> = observer(({ def, statusContext, values }) => {
    // so a change from any picker re-renders this one
    statusContext.subscribeUpdate();

    const selected = statusContext.getFilterValues(def.id);
    // selected but unavailable values stay visible, marked "! ", like the sidebar's meta chooser
    const missing = Array.from(selected).filter(v => !values.includes(v)).sort();
    const missingKey = missing.join('\n');
    // options aren't final until outcomes are in
    const unsettled = !!def.needsOutcomes && statusContext.outcomesPending;
    const noMatch = !unsettled && selected.size > 0 && missing.length === selected.size;
    const tags: FilterTag[] = useMemo(() => {
        const all = missingKey ? [...values, ...missingKey.split('\n')] : values;
        const missingSet = new Set(unsettled || !missingKey ? [] : missingKey.split('\n'));
        return all.map(v => {
            const prefix = missingSet.has(v) ? "! " : "";
            return { key: v, name: `${prefix}${def.displayValue?.(v, all) ?? v}`, title: def.tooltipValue ? `${prefix}${def.tooltipValue(v)}` : undefined };
        });
    }, [values, missingKey, unsettled, def]);
    const selectedItems: FilterTag[] = tags.filter(t => selected.has(t.key as string));

    const onResolveSuggestions = useCallback((filterText: string, selectedTags?: ITag[]): FilterTag[] => {
        const excluded = new Set((selectedTags ?? []).map(t => t.key));
        const pinned = def.pinnedValue?.(statusContext);
        const remaining = tags.filter(t => values.includes(t.key as string) && !excluded.has(t.key))
            .sort((a, b) => Number(b.key === pinned) - Number(a.key === pinned));
        const lower = filterText.trim().toLowerCase();
        return !lower ? remaining : remaining.filter(t => t.name.toLowerCase().indexOf(lower) >= 0);
    }, [tags, values, def, statusContext]);

    return <TooltipHost content={noMatch ? `${def.label.toLowerCase()} value(s) missing in this test` : undefined} directionalHint={DirectionalHint.rightCenter}>
      <TagPicker
        styles={{ root: { width: 320, border: `1px solid ${noMatch ? getStatusColors().get(StatusColor.Failure) : "transparent"}` }, input: { height: 28, width: 40 }, itemsWrapper: { marginRight: 3, marginBottom: 2 } }}
        inputProps={{ placeholder: "Select..." }}
        onRenderItem={onRenderFilterItem}
        onRenderSuggestionsItem={onRenderFilterSuggestionsItem}
        removeButtonAriaLabel="Remove"
        selectionAriaLabel={`Selected ${def.label.toLowerCase()}`}
        selectedItems={selectedItems}
        onResolveSuggestions={onResolveSuggestions}
        onEmptyResolveSuggestions={(selectedTags) => onResolveSuggestions('', selectedTags)}
        getTextFromItem={getTextFromFilterTag}
        onChange={(items) => statusContext.setFilterValues(def.id, (items ?? []).map(i => i.key as string))}
      />
    </TooltipHost>
});

// Callout rather than ContextualMenu (fights nested controls); clicks in nested Fluent popups count as inside
const isInsideNestedFluentPopup = (ev: Event): boolean => {
    // resize events target window, which has no closest
    const target = ev.target;
    return target instanceof Element && !!target.closest('.ms-Callout, .ms-Suggestions-container');
};

// the 1px border keeps buttons aligned with the filter indicator, disabled state must not recolor it
const actionButtonStyles = {
    root: { height: 36, border: "1px solid transparent", padding: "10px 8px 10px 8px" },
    rootDisabled: { borderColor: "transparent" }
} satisfies IButtonStyles;

// shown only when the tracker opened on one environment
const IssueScopeToggle: React.FC<{ statusContext: TestIssueContext }> = observer(({ statusContext }) => {
    statusContext.subscribeUpdate();

    const focus = statusContext.focus;
    if (!focus) return null;

    const enabled = statusContext.scopeEnabled;
    const palette = getHordeTheme().palette;
    const tooltip = `Scope issues to ${focus.label}`;

    return <Stack verticalAlign="center" style={{ marginLeft: 6 }}>
        {/* no max width, so the tooltip stays on one line */}
        <TooltipHost directionalHint={DirectionalHint.bottomCenter} tooltipProps={{ maxWidth: null }}
            content={<span style={{ whiteSpace: 'nowrap' }}>{tooltip}</span>}>
            <IconButton
                toggle checked={enabled}
                iconProps={{ iconName: "BullseyeTarget" }}
                styles={{
                    root: { width: 28, height: 28, borderRadius: 4 },
                    rootHovered: { backgroundColor: palette.neutralLight },
                    rootPressed: { backgroundColor: palette.neutralLight },
                    rootChecked: { backgroundColor: palette.themePrimary },
                    rootCheckedHovered: { backgroundColor: palette.themeDark },
                    rootCheckedPressed: { backgroundColor: palette.themeDark },
                    icon: { fontSize: 16, color: palette.neutralPrimary, opacity: 0.55 },
                    iconHovered: { color: palette.neutralPrimary, opacity: 1 },
                    // the dark theme's palette.white is dark
                    iconChecked: { color: "#FFFFFF", opacity: 1 }
                }}
                ariaLabel={tooltip}
                onClick={() => statusContext.setScopeEnabled(!enabled)}
            />
        </TooltipHost>
    </Stack>;
});

const IssueFilterBar: React.FC<{ statusContext: TestIssueContext }> = observer(({ statusContext }) => {
    statusContext.subscribeUpdate();

    const [isOpen, setIsOpen] = useState(false);
    const buttonRef = useRef<HTMLDivElement | null>(null);

    const loading = testIssueHandler.queryPhaseOutcomesLoading;

    // the Show resolved count is only visible while open, so its outcomes are fetched then
    useEffect(() => {
        if (isOpen && !loading) statusContext.ensureResolvedOutcomesLoaded();
    }, [isOpen, loading, statusContext, statusContext.updated]);
    const externalUpdated = testIssueHandler.externalIssuesUpdated;
    const sidebarMetaKey = Array.from(statusContext.dataHandler.filterState.metadata?.entries() ?? []).map(([k, v]) => `${k}:${v.join(',')}`).sort().join('|');

    // scopedIssues is a fresh array per call, so key on its inputs
    const valuesByDef = useMemo(() => {
        const issues = statusContext.scopedIssues;
        const map = new Map<string, string[]>();
        issueFilterDefs.filter(def => def.kind === 'multiselect').forEach(def => {
            const values = new Set<string>();
            issues.forEach(issue => def.getValues(issue, statusContext).forEach(v => v && values.add(v)));
            map.set(def.id, Array.from(values).sort());
        });
        return map;
    }, [statusContext, statusContext.updated, loading, sidebarMetaKey, externalUpdated]);

    // some filter has selections but none are available
    const hasNoMatch = issueFilterDefs.some(def => {
        if (def.needsOutcomes && statusContext.outcomesPending) return false;
        const selected = statusContext.getFilterValues(def.id);
        const values = valuesByDef.get(def.id);
        return !!values && selected.size > 0 && !Array.from(selected).some(v => values.includes(v));
    });

    const borderColor = hasNoMatch ? getStatusColors().get(StatusColor.Failure)
        : statusContext.hasActiveFilters ? getHordeTheme().palette.themePrimary : "transparent";

    const isFilterIdle = !hasNoMatch && !statusContext.hasActiveFilters;

    return <>
        <TooltipHost content={hasNoMatch ? "some filter value(s) missing in this test" : undefined} directionalHint={DirectionalHint.bottomCenter}>
        <div ref={buttonRef} style={{ display: 'inline-block' }}>
            <CommandBarButton
                className={getCustomClasses().actionBar}
                iconProps={{ iconName: "PageListFilter" }}
                styles={{ ...actionButtonStyles, root: { ...actionButtonStyles.root, border: `1px solid ${borderColor}` }, label: { opacity: isFilterIdle ? 0.55 : 1 }, labelHovered: { opacity: 1 } }}
                onClick={() => setIsOpen(v => !v)}
                text="Filter Issues"
            />
        </div>
        </TooltipHost>
        {isOpen &&
            <Callout
                target={buttonRef}
                onDismiss={() => setIsOpen(false)}
                preventDismissOnEvent={isInsideNestedFluentPopup}
                setInitialFocus={false}
                isBeakVisible={false}
                directionalHint={DirectionalHint.bottomLeftEdge}
            >
                <Stack tokens={{ childrenGap: 10 }} style={{ margin: '10px 12px', minWidth: 400 }}>
                    {statusContext.hasActiveFilters &&
                        <DefaultButton
                            iconProps={{ iconName: "ClearFilter" }}
                            text="Clear filters"
                            onClick={() => statusContext.clearFilters()}
                            style={{ fontSize: 12, height: 26, alignSelf: 'flex-start' }}
                        />
                    }
                    {issueFilterDefs.map(def =>
                        <Stack key={def.id} horizontal verticalAlign="start" tokens={{ childrenGap: 8 }}>
                            <Label style={{ width: 60, fontSize: 12, padding: 0, paddingTop: 6 }}>{def.label}</Label>
                            {def.kind === 'text'
                                ? <SearchBox styles={{ root: { width: 320 } }} placeholder="Search..."
                                    value={statusContext.getFilterText(def.id)}
                                    onChange={(_, value) => statusContext.setFilterText(def.id, value ?? '')} />
                                : <IssueMultiSelectFilter def={def} statusContext={statusContext} values={valuesByDef.get(def.id) ?? []} />
                            }
                        </Stack>
                    )}
                    <Checkbox
                        label={`Show resolved (${statusContext.resolvedIssueCount})`}
                        title="Include known issues whose related phases all succeeded"
                        styles={{ label: { fontSize: 12 } }}
                        checked={statusContext.showResolved}
                        onChange={(_, checked) => statusContext.setShowResolved(!!checked)}
                    />
                </Stack>
            </Callout>
        }
    </>;
});

export const TestIssuesView: React.FC<{ handler: TestDataHandler, status: TestMetaStatus, focus?: TrackerFocus, initialIssueKey?: string, onFilterChange?: (testId: string, filters: string[]) => void, onDismiss?: () => void, onSelect?: (issue?: TestIssueType, context?: TestIssueContext, force?: boolean) => void, navigateRef?: React.MutableRefObject<NavigateToIssueFn | undefined> }> = observer(({handler, status, focus, initialIssueKey, onFilterChange, onDismiss, onSelect, navigateRef}) => {
    // focus is not a dep: a new one re-scopes the context, it does not rebuild it
    const statusContext = useMemo(() => new TestIssueContext(handler, status, focus), [handler, status]);
    const [selectionCount, setSelectedCount] = useState<number>(0);
    const [disbandableCount, setDisbandableCount] = useState<number>(0);
    const [disbandTargets, setDisbandTargets] = useState<TestIssueType[] | undefined>();
    const [state, setState] = useState<{ message?: string, type?: MessageBarType, submitting?: boolean }>({});
    const [externalAssociationFor, setExternalAssociationFor] = useState<TestIssueType | undefined>();
    const listRef = useRef<List>();
    const listBoundaryRef = useRef<HTMLDivElement | null>(null);
    const listResizeObserver = useRef<ResizeObserver | null>(null);
    const rowRefs = useRef<Map<string, HTMLElement | null>>(new Map());
    // pending scroll target: the issue we still need to bring into view
    const focusIssueRef = useRef<string | undefined>(undefined);
    // keep honoring the focus target until this time, so a post-select split-screen resize can still recover the scroll
    const focusUntilRef = useRef<number>(0);
    const consumedInitialKeyRef = useRef<string | undefined>();

    statusContext.setOnFilterChangeCallback(onFilterChange);
    statusContext.setOnDismissCallback(onDismiss);
    handler.subscribeToFilter();

    const registerRow = useCallback((key: string, el: HTMLElement | null) => {
        if (el) rowRefs.current.set(key, el);
        else rowRefs.current.delete(key);
    }, []);

    // Scroll the pending focus target into view if it isn't already. Keeps the target set until the
    // post-select settle window elapses, so a split-screen resize triggered by onSelect can still recover it.
    const applyFocusScroll = useCallback(() => {
        const key = focusIssueRef.current;
        if (!key) return;
        const boundary = listBoundaryRef.current;
        if (!boundary) return;

        const rowEl = rowRefs.current.get(key);
        if (!rowEl) {
            if (Date.now() >= focusUntilRef.current) {
                focusIssueRef.current = undefined;
                return;
            }
            // Row isn't paged in yet: use scrollToIndex to force the list to load the page containing it.
            // Once it renders, onPagesUpdated re-invokes this and we position it precisely below.
            const index = statusContext.filteredIssues.findIndex(i => i.key === key);
            if (index !== -1) listRef.current?.scrollToIndex(index, undefined, ScrollToMode.top);
            return;
        }

        // Row is rendered, so we can position it from live geometry rather than relying on the List's
        // page-height estimates, which go stale when the container is resized without a window resize.
        const rowRect = rowEl.getBoundingClientRect();
        const listRect = boundary.getBoundingClientRect();
        const topLimit = listRect.top + issueListHeaderHeight;

        // 1px tolerance so a row aligned exactly to the header edge still counts as visible.
        if (rowRect.top >= topLimit - 1 && rowRect.bottom <= listRect.bottom + 1) {
            focusIssueRef.current = undefined;
            return;
        }

        if (Date.now() >= focusUntilRef.current) {
            focusIssueRef.current = undefined;
            return;
        }

        const scroller = findScrollableAncestor(rowEl, boundary);
        if (scroller) {
            scroller.scrollTop += rowRect.top - topLimit;
        } else {
            rowEl.scrollIntoView({ block: 'start' });
        }
    }, [statusContext]);

    const scrollToIssue = useCallback((item: TestIssueType) => {
        focusIssueRef.current = item.key;
        focusUntilRef.current = Date.now() + 750; // settle window covering the onSelect-driven resize
        // Reschedule to append after onSelect trigger
        requestAnimationFrame(() => {
            requestAnimationFrame(() => applyFocusScroll());
        });
    }, [applyFocusScroll]);

    // Virtualized rows page in asynchronously; retry the scroll on each page load until the target is visible.
    const onPagesUpdated = useCallback((pages: IPage<TestIssueType>[]) => {
        const loaded = pages.filter(page => page.items && !page.isSpacer).flatMap(page => page.items ?? []);
        if (loaded.length === 0) return;
        applyFocusScroll();
    }, [applyFocusScroll]);

    // The list shrinks when onSelect opens the split view; re-run the scroll once the new size settles.
    const setListBoundary = useCallback((el: HTMLDivElement | null) => {
        listBoundaryRef.current = el;
        listResizeObserver.current?.disconnect();
        listResizeObserver.current = null;
        if (el && typeof ResizeObserver !== 'undefined') {
            const observer = new ResizeObserver(() => {
                if (!focusIssueRef.current) return;
                requestAnimationFrame(() => applyFocusScroll());
            });
            observer.observe(el);
            listResizeObserver.current = observer;
        }
    }, [applyFocusScroll]);

    useEffect(() => {
        testIssueHandler.query([status.test])
            .then(() => {
                const allTestIssues = testIssueHandler.getAllIssuesByTestId(status.test.id);
                statusContext.setKnownIssues(allTestIssues);
            });
    }, [status, statusContext, statusContext.phasesWithError]);

    // arm a period out, PollBase.start polls straight away
    useEffect(() => {
        consumedInitialKeyRef.current = undefined;
        const armId = setTimeout(() => statusContext.start(), testIssueRefreshTime);
        return () => { clearTimeout(armId); statusContext.dispose(); };
    }, [statusContext]);

    useEffect(() => { statusContext.setFocus(focus) }, [statusContext, focus]);

    // a listed opener is only known to be outside the scope once the outcomes are in
    const openerKeyRef = useRef<string | undefined>(undefined);
    useEffect(() => {
        const key = openerKeyRef.current;
        if (!key || statusContext.outcomesPending) return;
        openerKeyRef.current = undefined;
        const issue = statusContext.allIssues.find(i => i.key === key);
        if (issue) statusContext.widenScopeForOpener(issue);
    }, [statusContext, statusContext.updated, statusContext.outcomesPending]);

    // hold the pulse while submitting or a dialog is open
    const listBusy = state.submitting || !!disbandTargets?.length || !!externalAssociationFor;
    useEffect(() => {
        if (!listBusy) return;
        statusContext.pauseRefresh();
        return () => statusContext.resumeRefresh();
    }, [statusContext, listBusy]);

    useEffect(() => {
        if (!!statusContext.phases) {
            const phases = Array.from(statusContext.phasesWithError);
            testIssueHandler.queryLatestOutcomes(statusContext.outcomeStreams, phases);
        }
    }, [statusContext, statusContext.phases, statusContext.phasesWithError]);

    useEffect(() => {
        if (statusContext.knownIssues !== undefined) {
            // check if there is an issue nav info and if it is, force select the issue to focus
            const issueNavInfo = userStorage.getItem(StoreKey.IssueNavInfo);
            if (!!issueNavInfo || !!initialIssueKey) {
                const findIssue = (key?: string) => statusContext.knownIssues!.find(i => i.key === key) ?? statusContext.unAcknowlegeIssues.find(i => i.key === key);
                // restore the rest of the selection first, the focused issue anchors it below
                selection.setChangeEvents(false);
                const restored = (issueNavInfo?.selectedKeys ?? []).map(findIssue).filter((i): i is TestIssueType => !!i);
                // pin the whole selection, the pending effect selects the filtered-out rows once rendered
                const hidden = restored.filter(i => statusContext.isIssueHidden(i));
                statusContext.pinIssues(restored);
                if (hidden.length) pendingSelectRef.current = hidden;
                restored.forEach(i => { if (!hidden.includes(i)) selection.setKeySelected(i.key, true, false) });
                selection.setChangeEvents(true);
                const initialKey = initialIssueKey !== consumedInitialKeyRef.current ? initialIssueKey : undefined;
                const focusKey = initialKey ?? issueNavInfo?.issueKey;
                const issue = findIssue(focusKey);
                // retried unscoped when the scope hides the opened issue, the update re-runs this effect
                const loadable = !!issue && statusContext.isIssueLoadable(issue);
                if (initialKey && !loadable && statusContext.widenScopeForOpener(issue)) return;
                // skip hidden stale issues
                if (!!issue && loadable) {
                    // a filtered-out focus has no row yet, select and scroll once it renders
                    const newlyPinned = statusContext.isIssueHidden(issue) && statusContext.pinIssues([issue]);
                    if (newlyPinned || pendingSelectRef.current?.includes(issue)) {
                        pendingSelectRef.current = [issue, ...(pendingSelectRef.current ?? []).filter(i => i !== issue)];
                    }
                    onSelect?.(issue, statusContext, true);
                    scrollToIssue(issue);
                    selection.setKeySelected(focusKey!, true, true);
                    consumedInitialKeyRef.current = initialIssueKey;
                    if (initialKey) openerKeyRef.current = initialKey;
                }
                userStorage.setItem(StoreKey.IssueNavInfo, undefined);
            }
        }
    }, [statusContext, statusContext.updated, onSelect, scrollToIssue, initialIssueKey]);

    statusContext.subscribeUpdate();

    const onSetFingerprintLink = useCallback(async (items: TestIssueType[]) => {
        state.message = undefined;
        state.type = undefined;

        if (items.length < 1) {
            state.message = "No issues selected";
            state.type = MessageBarType.warning;
            state.submitting = false;
            setState({ ...state });
            return;
        }

        state.submitting = true;
        setState({ ...state });
        const target = items.filter(i => i.isProxy).sort((a, b) => (a.startDate?.getTime() ?? 0) - (b.startDate?.getTime() ?? 0)).at(0) ?? items.at(0)!;
        items = items.filter(i => i !== target);

        let finalItem: TestIssueType | undefined;
        try {

            const fingerprints = new Set(target.errorFingerprints);
            const newFingerprints = new Set(items.flatMap(i => i.errorFingerprints));

            const phaseIds = new Set(target.phases?.map(p => p.phaseId));
            const newPhaseIds = new Set(items.flatMap(i => i.phases?.map(p => p.phaseId) ?? []));
            const diffPhaseIds = newPhaseIds.difference(phaseIds);

            if (items.length > 0 && newFingerprints.difference(fingerprints).size === 0 && diffPhaseIds.size === 0) {
                state.submitting = false;
                state.message = `Already part of Test Issue ${target.displayName}`;
                state.type = MessageBarType.warning;
                setState({ ...state });
                // re-evaluate un-acknowledge issues to clean stale issues
                statusContext.updateUnAcknowledgeIssues();

            } else {

                target.errorFingerprints = Array.from(fingerprints.union(newFingerprints));
                if (!target.phases) { target.phases = [] };
                if (diffPhaseIds.size > 0) {
                    const phases = items.flatMap(i => i.phases);
                    diffPhaseIds.forEach(phaseId => {
                        target.phases!.push(phases?.find(p => !!p && p.phaseId === phaseId)!);
                    });
                    target.setUpdated();
                }

                if (target.isProxy) {
                    if(await target.commit()) {
                        finalItem = target;
                    } else {
                        (target as TestIssueProxy).revert();
                    }
                } else {
                    finalItem = await statusContext.acknowledgeIssue(target as TestIssue, (_, message) => {
                        state.message = message;
                        state.type = MessageBarType.warning;
                    });
                }

                if (finalItem) {
                    await Promise.all(items.map(item => statusContext.disbandIssue(item)));
                } else {
                    state.message = `Failed to save changes to Test Issue ${target.displayName}`;
                    state.type = MessageBarType.error;
                }

                state.submitting = false;
                setState({ ...state });

            }
        } catch (reason) {
            state.submitting = false;
            state.message = String(reason);
            state.type = MessageBarType.error;
            setState({ ...state });
        }

        return finalItem;
    }, [state, statusContext]);

    const onFilterPhases = useCallback(() => {
        const fingerprints = new Set(selection.getSelection().flatMap(i => i.errorFingerprints));
        statusContext.triggerOnFilterChangeCallback(statusContext.testStatus.test.id, fingerprints.values().map(f => `!${f}`).toArray());
        statusContext.triggerOnDismissCallback();
    }, [statusContext]);

    const sidebarMetaKey = Array.from(handler.filterState.metadata?.entries() ?? []).map(([k, v]) => `${k}:${v.join(',')}`).sort().join('|');
    // status comes from the external issue, so refilter when one changes
    const externalUpdated = testIssueHandler.externalIssuesUpdated;
    const issues: TestIssueType[] = useMemo(() => statusContext.filteredIssues, [statusContext, statusContext.updated, statusContext.outcomesPending, sidebarMetaKey, externalUpdated]);
    const duplicateGroups = useMemo(() => statusContext.duplicateIssueGroups, [statusContext, statusContext.updated]);

    const initMetaKey = useRef(sidebarMetaKey);
    useEffect(() => {
        if (initMetaKey.current === sidebarMetaKey) return; // the context already gathered on construction
        initMetaKey.current = sidebarMetaKey;
        statusContext.init();
    }, [statusContext, sidebarMetaKey]);

    // keyed on the issue set, not updated, so a filter change doesn't re-fire the prefetch
    const allIssueKeys = statusContext.prefetchKey;
    useEffect(() => {
        if (!testIssueHandler.queryPhaseOutcomesLoading) statusContext.ensureIssuePhaseOutcomesLoaded();
    }, [statusContext, allIssueKeys, testIssueHandler.queryPhaseOutcomesLoading]);

    // fetch summaries the search would otherwise miss
    const summaryFilterText = statusContext.getFilterText('summary');
    useEffect(() => {
        statusContext.ensureSummariesForSearch();
    }, [statusContext, summaryFilterText, allIssueKeys, statusContext.isKnownIssuesLoaded, statusContext.outcomesPending]);

    // pinned issues waiting for their row to render before they can be selected
    const pendingSelectRef = useRef<TestIssueType[] | undefined>(undefined);

    const selection = useMemo(() => new Selection({
        onSelectionChanged: () => {
            if (!pendingSelectRef.current) statusContext.syncPinnedIssues(selection.getSelection());
            const count = selection.getSelectedCount();
            setSelectedCount(count);
            // only acknowledged issues have a server side link to drop
            setDisbandableCount(selection.getSelection().filter(i => i.isProxy).length);
        },
        getKey: (item: TestIssueType, index?: number): string => {
            return item.key;
        }
    }), [statusContext]);

    // hand the whole selection to the next mount, the split panel merges the focused issue in
    useEffect(() => {
        return () => {
            const selectedKeys = selection.getSelection().map(i => i.key);
            if (!selectedKeys.length) return;
            const info = userStorage.getItem(StoreKey.IssueNavInfo) ?? {};
            userStorage.setItem(StoreKey.IssueNavInfo, { ...info, selectedKeys: selectedKeys });
        };
    }, [selection]);

    const onDisbandIssues = useCallback(async (items: TestIssueType[]) => {
        state.message = undefined;
        state.type = undefined;

        // a new issue has no server side link to drop, the detail panel disallows it too
        const targets = items.filter(i => i.isProxy);

        if (targets.length < 1) {
            state.message = "No acknowledged issues selected";
            state.type = MessageBarType.warning;
            state.submitting = false;
            setState({ ...state });
            return;
        }

        state.submitting = true;
        setState({ ...state });

        // a rejected post resolves false rather than throwing, so check every result
        const results = await Promise.allSettled(targets.map(item => statusContext.disbandIssue(item)));
        results.forEach(result => {
            if (result.status === 'rejected') console.debug(`Failed to disband test issue: ${result.reason}`);
        });
        const failed = results.filter(result => result.status === 'rejected' || !result.value).length;

        if (failed) {
            state.message = targets.length === 1? "Failed to disband the issue"
                            : failed === targets.length? `Failed to disband all ${failed} issues`
                            : `Failed to disband ${failed} of ${targets.length} issues`;
            state.type = MessageBarType.error;
        }

        // some issues left the list, the detail panel may be showing one of them
        if (failed < targets.length) onSelect?.(undefined, statusContext, true);
        // leave the failed ones selected so a retry is one click away
        if (!failed) selection.setAllSelected(false);

        state.submitting = false;
        setState({ ...state });
    }, [state, statusContext, selection, onSelect]);

    // Select + focus a row in the list, then open it in the detail panel.
    const navigateToIssue = useCallback<NavigateToIssueFn>((issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => {
        if (!issues.length) return;
        const toggleSelection = selection.getSelection().some(item => issues.some(i => i === item));
        if (toggleSelection) {
           issues.forEach(issue => selection.setKeySelected(issue.key, false, false));
        } else if (statusContext.pinIssues(issues.filter(i => statusContext.isIssueHidden(i)))) {
            pendingSelectRef.current = issues;
            onSelect?.(issues.at(0)!, context ?? statusContext, force ?? true);
            return;
        } else {
            issues.forEach(issue => selection.setKeySelected(issue.key, true, true));
        }
        const firstIssue = toggleSelection? selection.getSelection().at(0): issues.at(0)!;
        onSelect?.(firstIssue, context ?? statusContext, force ?? true);
        !!firstIssue && scrollToIssue(firstIssue);
    }, [onSelect, statusContext, scrollToIssue, selection]);

    useEffect(() => {
        const pending = pendingSelectRef.current;
        if (!pending) return;
        // match by key, a refresh may have replaced the issue objects
        const renderedKeys = new Set(issues.map(i => i.key));
        const knownKeys = statusContext.isKnownIssuesLoaded ? new Set(statusContext.allIssues.map(i => i.key)) : new Set(pending.map(p => p.key));
        const { waiting, ready } = settlePending(pending, renderedKeys, knownKeys);
        if (!waiting.length) {
            pendingSelectRef.current = undefined;
            statusContext.syncPinnedIssues(selection.getSelection());
            return;
        }
        if (!ready) {
            if (waiting.length < pending.length) pendingSelectRef.current = waiting;
            return;
        }
        // one change event after the ref is clear, so the pin sync sees the full selection
        selection.setChangeEvents(false);
        pendingSelectRef.current = undefined;
        waiting.forEach(issue => selection.setKeySelected(issue.key, true, true));
        selection.setChangeEvents(true);
        // no change event fires when every waiting key was already selected
        statusContext.syncPinnedIssues(selection.getSelection());
        scrollToIssue(waiting[0]);
    }, [issues, selection, scrollToIssue, statusContext]);

    // expose navigate to the sibling detail panel
    useEffect(() => {
        if (!navigateRef) return;
        navigateRef.current = navigateToIssue;
        return () => { navigateRef.current = undefined; };
    }, [navigateRef, navigateToIssue]);

    const columns = useMemo(() => getColumns(statusContext, navigateToIssue), [statusContext, navigateToIssue]);

    const onRenderRow = useMemo(() => onRenderRowFactory(
        (item: TestIssueType) => selection.isKeySelected(item.key),
        (item?: TestIssueType) => {
            onSelect?.(item, statusContext);
            item && scrollToIssue(item);
        }, registerRow), [statusContext, selection, scrollToIssue, onSelect, registerRow]);

    const customClasses = getCustomClasses();

    return <>
            <Stack horizontal style={{marginLeft: 0, marginTop: 0}}>
                {externalAssociationFor && <AssociateExternalIssueModal issue={externalAssociationFor} statusContext={statusContext} useSkip onClose={() => { setExternalAssociationFor(undefined) }} />}
                {!!disbandTargets?.length &&
                    <ConfirmChangeIssueModal
                        title={disbandTargets.length > 1? `Disband ${disbandTargets.length} Issues` : 'Disband Issue'}
                        text={disbandTargets.length > 1? `Are you sure you want to disband these ${disbandTargets.length} issues?` : 'Are you sure you want to disband this issue?'}
                        textButton="Disband"
                        onClick={() => onDisbandIssues(disbandTargets)}
                        onClose={() => setDisbandTargets(undefined)}
                    />
                }
                <CommandBarButton
                    className={customClasses.actionBar}
                    styles={actionButtonStyles}
                    iconProps={{ iconName: "Link" }}
                    disabled={selectionCount < 1 || state.submitting || statusContext.refreshing}
                    onClick={() => {
                        onSetFingerprintLink(selection.getSelection())
                            .then((target) => {
                                if (target) {
                                    onSelect?.(target, statusContext, true);
                                    setExternalAssociationFor(target);
                                }
                            })
                    }}
                    text={selectionCount < 1? "Link Issues": `Link ${selectionCount} Issue(s)`}
                />
                <CommandBarButton
                    className={customClasses.actionBar}
                    styles={actionButtonStyles}
                    iconProps={{ iconName: "RecycleBin" }}
                    disabled={disbandableCount < 1 || state.submitting || statusContext.refreshing}
                    onClick={() => setDisbandTargets(selection.getSelection().filter(i => i.isProxy))}
                    text={disbandableCount < 1? "Disband Issues": `Disband ${disbandableCount} Issue(s)`}
                />
                {statusContext.hasOnFilterChangeCallback &&
                    <CommandBarButton
                        className={customClasses.actionBar}
                        styles={actionButtonStyles}
                        iconProps={{ iconName: "Filter" }}
                        disabled={!selectionCount || state.submitting}
                        onClick={() => onFilterPhases()}
                        text="Filter Phases"
                    />
                }
                <IssueFilterBar statusContext={statusContext} />
                <IssueScopeToggle statusContext={statusContext} />
                <Stack grow horizontal horizontalAlign="end" verticalAlign="center">
                    <TestIssueRefreshIndicator statusContext={statusContext} />
                </Stack>
            </Stack>
            {!!state.message &&
                <Stack style={{marginLeft: 10, marginTop: 0, maxWidth: 500}}>
                    <MessageBar messageBarType={state.type ?? MessageBarType.error} isMultiline={false}
                        onDismiss={() => setState({})}
                        > {state.message} </MessageBar>
                </Stack>
            }
            {!!duplicateGroups.length &&
                <Stack style={{marginLeft: 10, marginTop: 0, maxWidth: 700}}>
                    <MessageBar messageBarType={MessageBarType.warning} isMultiline={true}>
                        {"Acknowledged more than once: "}
                        {duplicateGroups.map((group, index) =>
                            <React.Fragment key={`dup-${group[0].key}`}>
                                {index > 0 && ", "}
                                <Link onClick={() => {
                                        // Link Issues merges the selection, so it has to be this group alone
                                        selection.setAllSelected(false);
                                        navigateToIssue(group, statusContext, true);
                                    }}>{group[0].displayName}</Link>
                            </React.Fragment>
                        )}
                        {". Use Link Issues to merge them."}
                    </MessageBar>
                </Stack>
            }
            <Stack grow style={{flex: '1 1 auto', minHeight: 0, position:'relative', marginTop: 0}}>
                { !!statusContext.knownIssues &&
                    <div ref={setListBoundary} style={{ height: '100%' }}>
                        <ScrollablePane>
                            <DetailsList
                                styles={{ root: {overflowX: 'hidden !important'}}}
                                items={issues}
                                setKey={statusContext.testStatus.test.id}
                                getKey={(item, index) => `issue-${item.key}-${index}`}
                                compact={true}
                                columns={columns}
                                isHeaderVisible={true}
                                selectionMode={SelectionMode.multiple}
                                selection={selection}
                                layoutMode={DetailsListLayoutMode.justified}
                                onRenderDetailsHeader={onRenderDetailsHeader}
                                onRenderRow={onRenderRow}
                                listProps={{
                                    componentRef: (list: List) => { listRef.current = list; },
                                    onPagesUpdated: onPagesUpdated
                                }}
                            />
                        </ScrollablePane>
                    </div>
                }
                { !statusContext.knownIssues &&
                    <Stack horizontalAlign='center' style={{ width: "100%", position: "absolute", top: 24 }} tokens={{childrenGap: 8}}>
                        <Text style={{ fontSize: 24 }}>Loading Data</Text>
                        <Spinner size={SpinnerSize.large} />
                    </Stack>
                }
            </Stack>
        </>
});

export const testIssueColor = (isUnacknowledged?: boolean) => {
    if (isUnacknowledged) {
        const theme = getHordeTheme();
        return theme.palette.magenta;
    } else {
        const statusColor = dashboard.getStatusColors();
        return statusColor.get(StatusColor.User2);
    }
}

export const issueBadgeBackground = (item: TestIssueType, phaseCount?: number) => {
    const statusColor = dashboard.getStatusColors();
    const theme = getHordeTheme();

    if (!item.isProxy) {
        // new issue
        return theme.palette.magenta;
    }
    if (phaseCount !== undefined && !phaseCount) {
        // stale issue
        return statusColor.get(StatusColor.Waiting);
    }
    // ack issue
    return statusColor.get(StatusColor.User2);
}

export const TestIssueStatus: React.FC<{ issue: TestIssueType, statusContext?: TestIssueContext, phaseCount?: number }> = observer(({ issue, statusContext, phaseCount: phaseCountOverride }) => {

    const contextPhaseCount = useMemo(() => statusContext?.getPhaseCount(issue), [issue, issue.updated, statusContext, statusContext?.updated]);
    const phaseCount = phaseCountOverride ?? contextPhaseCount;

    issue.subscribeUpdated();
    testIssueHandler.subscribeToExternalIssuesUpdate();

    const issueDays = useMemo(() => issue.isProxy? Math.floor((Date.now() - issue.startDate.getTime()) / (1000 * 60 * 60 * 24)) : 0, [issue]);

    return <Stack style={{ padding: '2px 8px', borderRadius: 3, backgroundColor: issueBadgeBackground(issue, phaseCount), cursor: 'default', position: 'relative' }} horizontal horizontalAlign="center" verticalAlign="center">
                <Text style={{overflow: 'hidden', whiteSpace: 'nowrap', color: 'white', fontSize: 11}} title={issue.status}>{issue.status}</Text>
                {!!issueDays &&
                    <Text style={{ fontSize: 8, position: 'absolute', color: 'white', userSelect: "none", top: -1, left: 1 }} title={`${issueDays} days since ack`}>{issueDays > maxDays? `${maxDays}+` : issueDays}</Text>
                }
            </Stack>
});

export const TestIssueDisplayNameSimple: React.FC<{ issue: TestIssueType }> = observer(({ issue }) => {

    issue.subscribeUpdated();
    const theme = getHordeTheme();

    const externalIssueUrl = issue.externalIssueKey && dashboard.externalIssueService? `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}` : undefined;

    const textNode = <Text style={{fontSize: 11, fontWeight: 800, color: theme.palette.neutralDark, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: !externalIssueUrl? 'default' : 'pointer'}}>{issue.displayName}</Text>;

    return <Stack horizontal verticalAlign="center" style={{ padding: 4 }}>
                    {!externalIssueUrl && textNode }
                    {!!externalIssueUrl && <Link href={externalIssueUrl} target="_blank">{textNode}</Link>}
            </Stack>
});

export const TestIssueSummarySimple: React.FC<{ issue: TestIssueType }> = observer(({ issue }) => {

    issue.subscribeUpdated();

    return <Stack horizontal verticalAlign="center" verticalFill style={{ cursor: 'default', maxWidth: 700 }}>
                <Text style={{fontSize: 11, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap'}}>{issue.summary}</Text>
            </Stack>
});

const KnownTestIssueStatusCard: React.FC<{ issue: TestIssueType, streamId?: string, trackerHref?: string, onOpenTracker?: () => void }> = observer(({ issue, streamId, trackerHref, onOpenTracker }) => {
    useEffect(() => {
        if (!issue.externalIssueKey || !streamId || !dashboard.externalIssueService) return;
        testIssueHandler.queryExternalIssues(streamId, [issue.externalIssueKey])
            .catch(reason => console.error(`Failed to query external issue state: ${reason}`));
    }, [issue, streamId]);

    return <Stack tokens={{childrenGap: 5}} style={{paddingRight: 10}} horizontal verticalAlign="center">
                {!!trackerHref && <Link href={trackerHref} title="Open in tracker" onClick={(ev) => handleLinkClick(ev, () => onOpenTracker?.())} style={{ display: 'flex', alignItems: 'center', paddingLeft: 3 }} styles={{ root: { textDecoration: 'none', selectors: { ':hover': { textDecoration: 'none' }, ':active': { textDecoration: 'none' } } } }}><FontIcon iconName="Bug" style={{ fontSize: 14 }} /></Link>}
                <Stack style={{minWidth: 45, paddingLeft: 3}}><TestIssueStatus issue={issue}/></Stack>
                <TestIssueDisplayNameSimple issue={issue}/>
                <TestIssueSummarySimple issue={issue}/>
            </Stack>;
});

// hover trigger overlaid on a known-issue status indicator, showing the matched issue's status/name/summary
export const KnownTestIssueHoverCard: React.FC<{ issue: TestIssueType, streamId?: string, directionalHint?: DirectionalHint, triggerStyle?: React.CSSProperties, trackerHref?: string, onOpenTracker?: () => void }> = ({ issue, streamId, directionalHint, triggerStyle, trackerHref, onOpenTracker }) => {
    const theme = getHordeTheme();
    return <HoverCard
                plainCardProps={{
                    onRenderPlainCard: () => <KnownTestIssueStatusCard issue={issue} streamId={streamId} trackerHref={trackerHref} onOpenTracker={onOpenTracker}/>,
                    directionalHint: directionalHint ?? DirectionalHint.topLeftEdge,
                    calloutProps: { isBeakVisible: false, styles: { root: { border: `1px solid ${theme.palette.neutralTertiaryAlt}` } } }
                }}
                type={HoverCardType.plain} cardOpenDelay={150} cardDismissDelay={trackerHref ? 300 : 100} sticky={false} styles={{host: {width: '100%'}}}
            >
                <div style={{ position: 'absolute', zIndex: 100, ...triggerStyle }}/>
            </HoverCard>
}

export const TestIssueDisplayName: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, isAlt?: boolean }> = observer(({ issue, statusContext, isAlt }) => {
    const [result, setResult] = useState<TestPhaseOutcomeResult | undefined>();
    const outcome = result?.outcome;

    useEffect(() => {
        let cancelled = false;
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            statusContext.resolveIssueOutcome(issue, () => cancelled, r => { if (!cancelled) setResult(r) });
        }
        return () => { cancelled = true };
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated])

    issue.subscribeUpdated();

    const theme = getHordeTheme();

    const externalIssueUrl = issue.externalIssueKey && dashboard.externalIssueService? `${dashboard.externalIssueService.url}/browse/${issue.externalIssueKey}` : undefined;

    const textNode = <Text title={issue.displayName} style={{minWidth: 0, maxWidth: isAlt? 300 : undefined, fontSize: isAlt? 12 : 11, fontWeight: 800, color: isAlt? theme.palette.neutralDark : theme.palette.neutralSecondaryAlt, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: !externalIssueUrl? 'default' : 'pointer'}}>{issue.displayName}</Text>;
    const iconColor = outcome? getPhaseOutcomeColor(outcome) : undefined;
    const iconName = outcome === TestPhaseOutcome.Interrupted? "IncidentTriangle" : outcome === TestPhaseOutcome.Success? "StatusCircleInner" : "TriangleShapeSolid"

    return <Stack horizontal verticalAlign="center" style={{ padding: 2, minWidth: 0 }}>
                <Stack style={{ paddingRight: 5, cursor: 'default' }} title={outcome} disableShrink>
                    {!outcome && <Spinner size={SpinnerSize.xSmall} />}
                    {!!outcome && <FontIcon style={{ fontSize: 14, color: iconColor }} iconName={iconName} />}
                </Stack>
                {!externalIssueUrl && textNode }
                {!!externalIssueUrl && <Link href={externalIssueUrl} target="_blank" style={{fontSize: 11, minWidth: 0, overflow: 'hidden'}}>{textNode}</Link>}
            </Stack>
});

export const TestIssueSummary: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, fingerprints?: string[] }> = observer(({ issue, statusContext, fingerprints }) => {
    const [altMessage, setAltMessage] = useState<string | undefined>();

    useEffect(() => {
        if (statusContext.isKnownIssuesLoaded && (!issue.summary || !!fingerprints )) {
            statusContext.fetchErrorSummary(issue, fingerprints).then((message) => {
                if (issue.isProxy || !!fingerprints) {
                    setAltMessage(message);
                } else if (message) {
                    issue.summary = message;
                    issue.setUpdated();
                }
            });
        }
    }, [statusContext, statusContext.updated, issue, issue.updated, fingerprints?.join()]);

    return <Stack horizontal verticalAlign="start" style={{ cursor: 'default' }}>
                <Text style={{fontSize: 11, overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap'}}>{!fingerprints? (issue.summary ?? altMessage) : (altMessage ?? issue.summary)}</Text>
            </Stack>
});

export const TestIssueRelatedHint: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void }> = observer(({ issue, statusContext, onSelect }) => {
    const [related, setRelated] = useState<TestIssueProxy[]>([]);

    useEffect(() => {
        if (!testIssueHandler.queryPhaseOutcomesLoading) {
            setRelated(statusContext.getRelatedStaleIssues(issue));
        }
    }, [testIssueHandler.queryPhaseOutcomesLoading, statusContext, statusContext.updated, issue, issue.updated]);

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    statusContext.subscribeUpdate();
    issue.subscribeUpdated();

    if (!related.length) return null;

    const renderCard = () =>
        <Stack style={{ padding: '8px 12px', maxWidth: 460 }} tokens={{ childrenGap: 6 }}>
            <Text style={{ fontSize: 12, fontWeight: 600 }}>Possible related issues</Text>
            <Text style={{ fontSize: 11 }}>Issues failed for the same phases (the error fingerprint may have drifted)</Text>
            <Stack tokens={{ childrenGap: 4 }} style={{ paddingTop: 2 }}>
                { related.map(known => {
                    const expectedPhaseNames = statusContext
                        .getExpectedPhaseRefs(known)
                        .filter(phase => issue.phases?.some(p => p.phaseId === phase.id))
                        .map(phase => phase.name);
                    return  <HoverCard
                                key={`r-${known.key}`}
                                plainCardProps={{
                                    onRenderPlainCard: (data) =>
                                        !data.summary? null : <Stack tokens={{childrenGap: 5}} style={{padding: 4, paddingRight: 10}} horizontal verticalAlign="center">
                                            <TestIssueSummarySimple issue={data}/>
                                        </Stack>,
                                    renderData: known,
                                    directionalHint: DirectionalHint.leftCenter,
                                    calloutProps: { isBeakVisible: false }
                                }}
                                type={HoverCardType.plain} cardOpenDelay={150} sticky={false} styles={{host: {width: '100%'}}}
                            >
                            <Stack horizontal verticalAlign="start" tokens={{ childrenGap: 6 }}>
                                <Stack style={{minWidth: 45, paddingLeft: 3}}><TestIssueStatus issue={known}/></Stack>
                                <Text style={{ fontSize: 11, fontWeight: 600, whiteSpace: 'nowrap', cursor: onSelect? 'pointer' : 'default' }} onClick={onSelect? (ev) => { ev.stopPropagation(); onSelect([known], statusContext) } : undefined}>{known.displayName}</Text>
                                <Stack tokens={{ childrenGap: 2 }} style={{maxWidth: 300}}>
                                    {
                                        expectedPhaseNames.slice(0, 3).map((name, idx) =>
                                            <Text key={`p=${idx}`}
                                                style={{ fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', direction: 'rtl', textAlign: 'right' }}
                                            >{name}</Text>
                                        )
                                    }
                                    { expectedPhaseNames.length > 3 && <Text style={{ fontSize: 11}}>(and {expectedPhaseNames.length - 3} more)...</Text> }
                                </Stack>
                            </Stack>
                        </HoverCard>
                    })
                }
            </Stack>
        </Stack>;

    return <HoverCard
                plainCardProps={{
                    onRenderPlainCard: renderCard,
                    directionalHint: DirectionalHint.topLeftEdge,
                    calloutProps: { isBeakVisible: false }
                }}
                type={HoverCardType.plain} cardOpenDelay={300} sticky={false}>
                <Link style={{ position: 'relative', cursor: onSelect? 'pointer' : 'default' }} title="Possibly related to a stale issue on the same phase"
                    onClick={onSelect? (ev) => { ev.stopPropagation(); onSelect(related, statusContext, true) } : undefined}>
                    <FontIcon iconName="Relationship" style={{ fontSize: 14, paddingLeft: 6 }} />
                    { related.length > 1 &&
                        <Text style={{ position: "absolute", left: 2, bottom: 0, fontSize: 8 }}>{related.length}</Text>
                    }
                </Link>
            </HoverCard>;
});

export const TestIssueLinks: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void }> = observer(({ issue, statusContext, onSelect }) => {
    issue.subscribeUpdated();

    const phaseCount = useMemo(() => statusContext.getPhaseCount(issue), [issue, issue.updated, statusContext, statusContext?.updated]);

    return <Stack tokens={{childrenGap: 5}} horizontal>
            { statusContext.hasOnFilterChangeCallback &&
                <Link style={{position: 'relative', cursor: 'pointer'}}
                    title="Filter phases"
                    onClick={() => {
                        statusContext.triggerOnFilterChangeCallback(statusContext.testStatus.test.id, issue.errorFingerprints.map(f => `!${f}`));
                        statusContext.triggerOnDismissCallback();
                    }}
                >
                    <FontIcon
                        iconName="Filter"
                        style={{fontSize: 14, paddingLeft: 6}}
                        />
                    <Text style={{position: "absolute", right: 0, bottom: 0, fontSize: 8}}>{phaseCount}</Text>
                </Link>
            }
            { !issue.isProxy && <TestIssueRelatedHint issue={issue} statusContext={statusContext} onSelect={onSelect} /> }
            { issue.isProxy && !!issue.id &&
                <Link style={{paddingLeft: 3, paddingTop: 3}} href={`/test-automation/issue/${issue.id}`} target="_blank" title="Open issue history">
                    <FontIcon iconName="TimeEntry" style={{cursor: 'pointer', fontSize: 14}}/>
                </Link>
            }
        </Stack>
});

const onRenderStreamsCard = (props: {streams?: Set<StreamData>, project: string}): JSX.Element => {
    const {streams, project} = props;
    return <Stack style={{pointerEvents: 'none', padding: 10, maxWidth: 600}} tokens={{childrenGap: 5}}>
                {project}: {Array.from(streams?.values().map(s => s.name) ?? []).join(', ')}
            </Stack>
}

export const TestIssueStreams: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext }> = observer(({ issue, statusContext }) => {
    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    testIssueHandler.subscribeToOutcomesArrived();
    statusContext.subscribeUpdate();

    const streams = useMemo(() => {
        const streamSet = new MapSet<StreamData>();
        statusContext.getIssueStreamIds(issue).forEach(streamId => {
            const streamData = projectStore.streamById(streamId);
            if (!!streamData) {
                streamSet.get(streamData.project?.name ?? "").add(streamData);
            }
        });
        return streamSet;
    }, [testIssueHandler.outcomesArrived, testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated]);

    const projects = useMemo(() => Array.from(streams?.entries().map(([key, ]) => key) ?? []).sort((a, b) => a.localeCompare(b)), [streams]);

    const DetailsCardProps = (item: {streams?: Set<StreamData>, project: string}): IPlainCardProps => ({
        onRenderPlainCard: onRenderStreamsCard,
        renderData: item,
        directionalHint: DirectionalHint.bottomLeftEdge,
        calloutProps: { isBeakVisible: false }
    });

    return <Stack tokens={{childrenGap: 2}}>
            { projects.map(p =>
                <HoverCard key={`p-${p}`}
                    plainCardProps={DetailsCardProps({streams: streams?.get(p), project: p})}
                    type={HoverCardType.plain} cardOpenDelay={300} sticky={false} styles={{host: {width: '100%'}}}>
                    <Stack style={{...issueStyles.linkTagSmall, paddingTop: 3, paddingBottom: 3, paddingLeft: 1, borderColor: statusContext.projectStreamColors.get(p)}}>
                        <Text style={{fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: 'default'}}>
                            {projects.length > 1 && !!p && `${p} `}
                                {Array.from(streams?.get(p).values().map(s => s.name) ?? []).map(s =>
                                        <span key={`s-${s}`} style={{...issueStyles.linkTagSmall, borderColor: statusContext.projectStreamColors.get(s)}}>{s}</span>
                                    )
                                }
                        </Text>
                    </Stack>
                </HoverCard>
            )}
            { testIssueHandler.queryPhaseOutcomesLoading && !projects.length &&
                <Spinner size={SpinnerSize.xSmall} />
            }
        </Stack>
});

const onRenderMetasCard = (metas: string[]): JSX.Element => {
    return <Stack style={{pointerEvents: 'none', padding: 10, maxWidth: 600}} tokens={{childrenGap: 5}}>
                {metas.join(', ')}
            </Stack>
}

export const TestIssuePlatforms: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext }> = observer(({ issue, statusContext }) => {
    const [metas, setMetas] = useState<MetadataRef[] | undefined>();

    useEffect(() => {
        let cancelled = false;
        const loading = testIssueHandler.queryPhaseOutcomesLoading;
        const reproduced = statusContext.getIssueMetadata(issue);
        // keep what is shown while loading until something replaces it
        if (reproduced.length || !loading) setMetas(reproduced);
        // not reproduced: show the worst outcome's metadata
        if (!reproduced.length) {
            statusContext.resolveIssueOutcome(issue, () => cancelled, r => { if (!cancelled && r.metadata.length) setMetas(r.metadata) });
        }
        return () => { cancelled = true };
    }, [testIssueHandler.outcomesArrived, testIssueHandler.queryPhaseOutcomesLoading, statusContext, issue, issue.updated])

    testIssueHandler.subscribeToQueryPhaseOutcomesLoading();
    testIssueHandler.subscribeToOutcomesArrived();
    statusContext.subscribeUpdate();

    const commonKeys = useMemo(() => MetadataRef.identifyCommonKeys(metas ?? []), [metas]);
    const isSamePlatform = useMemo(() => commonKeys.includes('Platform'), [metas]);
    const platformValues = useMemo(() => Array.from(new Set(metas?.map(m =>  m.getValue('Platform') || m.getValues().at(0)))), [metas]);
    const metaValues = useMemo(() => isSamePlatform? Array.from(new Set(metas?.map(m =>  m.getValuesExcept(commonKeys).at(0) || m.getValues().findLast(() => true)))): platformValues, [metas]);

    const DetailsCardProps: IPlainCardProps = ({
        onRenderPlainCard: onRenderMetasCard,
        renderData: metaValues,
        directionalHint: DirectionalHint.bottomLeftEdge,
        calloutProps: { isBeakVisible: false }
    });

    return <>
                { (!testIssueHandler.queryPhaseOutcomesLoading || !!metas?.length) &&
                    <HoverCard
                        plainCardProps={DetailsCardProps}
                        type={HoverCardType.plain} cardOpenDelay={300} sticky={false} styles={{host: {width: '100%'}}}>
                        <Stack style={{paddingTop: 4, paddingBottom: 4}}>
                            <Text style={{fontSize: 11, textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', cursor: 'default'}}>
                                {platformValues.join(', ')}
                            </Text>
                        </Stack>
                    </HoverCard>
                }
                { testIssueHandler.queryPhaseOutcomesLoading && !metas?.length &&
                    <Spinner size={SpinnerSize.xSmall} />
                }
            </>
});

export const ConfirmChangeIssueModal: React.FC<{ title: string, text: string, textButton: string, onClick: () => Promise<unknown>, onClose: () => void }> = ({ title, text, textButton, onClick, onClose }) => {
    const [state, setState] = useState({ submitting: false });

    return  <Dialog
                hidden={false}
                maxWidth={700}
                dialogContentProps={{
                    type: DialogType.normal,
                    title: title,
                    closeButtonAriaLabel: 'Close',
                    subText: text,
                }}
                modalProps={{ isBlocking: state.submitting }}
                onDismiss={() => onClose()}
            >
                <DialogFooter>
                    <PrimaryButton onClick={() => {
                        setState({submitting: true});
                        onClick().then(() => onClose())
                    }} text={textButton} disabled={state.submitting} />
                    <DefaultButton onClick={() => onClose()} text="Cancel" disabled={state.submitting}/>
                </DialogFooter>
            </Dialog>

}

// stricter than Jira's own 255 char hard limit on the summary field, leaving headroom for prefixes Jira may add
const summaryMaxLength = 250;

// hard-slices at maxLength, then backs up to the nearest word boundary so words aren't cut mid-word
const truncateToWordBoundary = (value: string, maxLength: number): string => {
    if (value.length <= maxLength) {
        return value;
    }
    const cut = value.slice(0, maxLength);
    const lastSpace = cut.lastIndexOf(' ');
    return lastSpace > 0 ? cut.slice(0, lastSpace) : cut;
};

// project/component/issueType id lookups scoped to a single stream's projects, for the Create New Issue tab
const getExternalProjectId = (projects: GetExternalIssueProjectResponse[], projectName?: string): string | undefined => {
    return projects.find(p => p.name === projectName)?.id;
};

const getExternalProjectComponentId = (projects: GetExternalIssueProjectResponse[], projectName?: string, componentName?: string): string | undefined => {
    if (!projectName || !componentName) {
        return undefined;
    }
    const project = projects.find(p => p.name === projectName);
    if (!project) {
        return undefined;
    }
    for (const id in project.components) {
        if (project.components[id] === componentName) {
            return id;
        }
    }
    return undefined;
};

const getExternalProjectIssueTypeId = (projects: GetExternalIssueProjectResponse[], projectName?: string, issueTypeName?: string): string | undefined => {
    if (!projectName || !issueTypeName) {
        return undefined;
    }
    const project = projects.find(p => p.name === projectName);
    if (!project) {
        return undefined;
    }
    for (const id in project.issueTypes) {
        if (project.issueTypes[id] === issueTypeName) {
            return id;
        }
    }
    return undefined;
};

const buildDefaultTicketDescription = async (issue: TestIssueType, statusContext: TestIssueContext): Promise<string> => {
    const sections: string[] = [];

    if (issue.summary) {
        sections.push(issue.summary);
    }

    if (issue.notes) {
        sections.push(issue.notes);
    }

    const phaseStatus = await statusContext.findFirstPhaseStatus(issue);
    if (phaseStatus) {
        sections.push(`Test phase report: ${window.location.origin}/test-automation?session=${phaseStatus.testDataId}&phase=${phaseStatus.key}`);
    }

    const phaseRefs = statusContext.getExpectedPhaseRefs(issue);
    if (phaseRefs.length) {
        const testName = statusContext.testStatus.test.name;
        const lines = phaseRefs.map(phase => `- ${testName}: ${phase.name}`);
        sections.push(`Tests and impacted phases:\n${lines.join('\n')}`);
    }

    return sections.join('\n\n');
};

const CreateTestIssueTicketTab: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onCreated: (key: string) => void, onClose: () => void }> = ({ issue, statusContext, onCreated, onClose }) => {

    const [projects, setProjects] = useState<GetExternalIssueProjectResponse[] | undefined>();
    const [state, setState] = useState<{ error?: string, newDesc?: string, newSummary?: string, submitting?: boolean, externalIssue?: CreateExternalIssueResponse, projectName?: string, componentName?: string, issueType?: string }>({ newSummary: issue.summary ? truncateToWordBoundary(issue.summary, summaryMaxLength) : issue.summary });

    const externalIssueProvider = dashboard.externalIssueService?.name;

    // gated: must be a proxy with no key, or the key this same POST response just returned
    const canCreate = issue.isProxy && (!issue.externalIssueKey || issue.externalIssueKey === state.externalIssue?.key);

    useEffect(() => {
        let cancelled = false;
        if (canCreate && !!statusContext.stream) {
            backend.getExternalIssueProjects(statusContext.stream).then(result => {
                if (!cancelled) setProjects(result);
            });
        }
        return () => { cancelled = true; };
    }, [statusContext.stream, canCreate]);

    // only fills the field while still untouched, so it never clobbers what the user typed
    useEffect(() => {
        let cancelled = false;
        if (canCreate) {
            buildDefaultTicketDescription(issue, statusContext).then(desc => {
                if (cancelled) return;
                setState(current => current.newDesc === undefined ? { ...current, newDesc: desc } : current);
            });
        }
        return () => { cancelled = true; };
    }, [issue, statusContext, canCreate]);

    if (!canCreate) {
        return <MessageBar messageBarType={MessageBarType.info} isMultiline={true} styles={{ root: { margin: 8 } }}>
            {!issue.isProxy
                ? "Acknowledge this issue before creating a tracking ticket."
                : `Already linked to ${issue.externalIssueKey} — remove the existing link first to create a new one.`}
        </MessageBar>;
    }

    if (!projects) {
        return <Stack horizontalAlign="center" style={{ padding: 24 }}><Spinner size={SpinnerSize.large} /></Stack>;
    }

    if (projects.length === 0) {
        return <MessageBar messageBarType={MessageBarType.warning} isMultiline={true} styles={{ root: { margin: 8 } }}>
            {`This stream has no ${externalIssueProvider} projects configured.`}
        </MessageBar>;
    }

    if (!state.projectName || !state.issueType) {
        const projectName = state.projectName ?? projects[0].name;
        const project = projects.find(p => p.name === projectName)!;

        let componentName: string | undefined;
        for (const id in project.components) {
            if (project.components[id] === state.componentName) {
                componentName = state.componentName;
                break;
            }
        }

        let issueType = state.issueType;
        if (!issueType) {
            const issueTypes: string[] = [];
            for (const id in project.issueTypes) {
                issueTypes.push(project.issueTypes[id]);
            }
            issueType = issueTypes.sort((a, b) => a.localeCompare(b))[0];
        }

        setState({ ...state, projectName: projectName, componentName: componentName, issueType: issueType });
        return null;
    }

    const onCreate = async () => {

        let error = "";

        const summary = state.newSummary?.trim().slice(0, summaryMaxLength);
        if (!summary) {
            error = "Please provide an issue summary";
        }

        const issueTypeId = getExternalProjectIssueTypeId(projects, state.projectName, state.issueType);
        if (!issueTypeId) {
            error = "Unable to get issue type id";
        }

        const componentId = getExternalProjectComponentId(projects, state.projectName, state.componentName);
        if (!componentId) {
            error = state.componentName ? "Unable to get component id for issue" : "Please select a component for the issue";
        }

        const projectId = getExternalProjectId(projects, state.projectName);
        if (!projectId) {
            error = "Unable to get project id for issue";
        }

        const streamId = statusContext.stream;
        if (!streamId) {
            error = "Unable to get stream id for issue";
        }

        if (error) {
            setState({ ...state, error: error });
            return;
        }

        state.submitting = true;
        setState({ ...state });

        try {

            const result = await testIssueHandler.createExternalIssue({
                testIssueId: (issue as TestIssueProxy).id!,
                streamId: streamId!,
                summary: summary!,
                projectId: projectId!,
                componentId: componentId!,
                issueTypeId: issueTypeId!,
                description: state.newDesc,
                hordeIssueLink: `${window.location.origin}/test-automation/issue/${(issue as TestIssueProxy).id}`
            });

            state.submitting = false;

            if (!result.key) {
                state.error = `Unable to create ${externalIssueProvider} issue, no key returned`;
                setState({ ...state });
            } else {
                // the backend has already persisted externalIssueKey onto the test issue, no follow-up link call needed
                onCreated(result.key);
                state.error = "";
                state.externalIssue = result;
                setState({ ...state });
            }

        } catch (reason) {
            state.submitting = false;
            state.error = String(reason);
            setState({ ...state });
        }
    };

    if (state.submitting) {
        return <Stack tokens={{ childrenGap: 40 }} styles={{ root: { padding: 8, paddingBottom: 24 } }}>
            <Stack grow verticalAlign="center" horizontalAlign="center" style={{ paddingTop: 12 }}>
                <Text variant="mediumPlus">{`Creating ${externalIssueProvider} Issue, One Moment Please...`}</Text>
            </Stack>
            <Stack verticalAlign="center">
                <Spinner size={SpinnerSize.large} />
            </Stack>
        </Stack>;
    }

    if (state.externalIssue) {
        const markdown = `${externalIssueProvider} issue [${state.externalIssue.link}](${state.externalIssue.link}) was created successfully.  \n\nPlease visit the new issue link to customize any necessary fields.`;

        return <Stack tokens={{ childrenGap: 12 }} styles={{ root: { padding: 8 } }}>
            <Stack tokens={{ childrenGap: 32 }}>
                <Markdown styles={{ root: { overflow: "auto", th: { fontSize: 12 } } }}>{markdown}</Markdown>
            </Stack>
            <Stack horizontal tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 16 } }}>
                <Stack grow />
                <PrimaryButton text="Ok" onClick={() => { onClose(); }} />
            </Stack>
        </Stack>;
    }

    const projectMenuProps: IContextualMenuProps = {
        shouldFocusOnMount: true,
        subMenuHoverDelay: 0,
        items: projects.map(p => {
            return {
                key: `external_project_id_${p.id}`,
                text: p.name,
                onClick: () => setState({ ...state, projectName: p.name, componentName: undefined, issueType: undefined })
            }
        })
    };

    const cproject = projects.find(p => p.name === state.projectName)!;

    type ComponentPickerItem = {
        key: string;
        name: string;
    }

    let components: string[] = [];
    for (const id in cproject.components) {
        components.push(cproject.components[id]);
    }

    components = components.sort((a, b) => a.localeCompare(b));

    const componentPickerItems: ComponentPickerItem[] = components.map(c => {
        return {
            key: `component_picker_item_${c}`,
            name: c
        }
    });

    let issueTypeItems = Object.keys(cproject.issueTypes).map(id => {
        const iname = cproject.issueTypes[id];
        return {
            key: `external_issuetype_id_${id}`,
            text: iname,
            onClick: () => setState({ ...state, issueType: iname })
        };
    });

    issueTypeItems = issueTypeItems.sort((a, b) => a.text.localeCompare(b.text));

    const issueTypeMenuProps: IContextualMenuProps = {
        shouldFocusOnMount: true,
        subMenuHoverDelay: 0,
        items: issueTypeItems
    };

    return <Stack tokens={{ childrenGap: 16 }} styles={{ root: { padding: 8 } }}>

        {!!state.error &&
            <MessageBar
                messageBarType={MessageBarType.error}
                onDismiss={() => setState({ ...state, error: undefined })}
                isMultiline={false}> {state.error} </MessageBar>
        }

        <Stack>
            <TextField label={`${externalIssueProvider} Issue Summary`}
                maxLength={summaryMaxLength}
                value={state.newSummary ?? ""}
                onChange={(ev, newValue) => {
                    ev.preventDefault();
                    setState({ ...state, newSummary: newValue ? newValue.slice(0, summaryMaxLength) : "" })
                }} />
        </Stack>
        <Stack horizontal tokens={{ childrenGap: 24 }}>
            <Stack>
                <Label>Project</Label>
                <DefaultButton style={{ textAlign: "left" }} menuProps={projectMenuProps} text={state.projectName} />
            </Stack>
            <Stack>
                <Label>Issue Type</Label>
                <DefaultButton style={{ textAlign: "left" }} menuProps={issueTypeMenuProps} text={state.issueType} />
            </Stack>
            <Stack grow>
                <Label>Component</Label>
                <TagPicker
                    itemLimit={1}
                    onResolveSuggestions={(filter, selected) => {
                        return componentPickerItems.filter(i => {
                            return !selected?.find(s => i.key === s.key) && i.name.toLowerCase().indexOf(filter.toLowerCase()) !== -1;
                        });
                    }}
                    onEmptyResolveSuggestions={(selected) => {
                        return componentPickerItems.filter(i => {
                            return !selected?.find(s => i.key === s.key);
                        });
                    }}
                    selectedItems={state.componentName ? [{ key: `component_picker_item_${state.componentName}`, name: state.componentName }] : []}
                    onChange={(items?) => {
                        if (items?.length) {
                            setState({ ...state, componentName: items[0].name });
                        } else {
                            setState({ ...state, componentName: undefined });
                        }
                    }}
                />
            </Stack>
        </Stack>
        <Stack>
            <Label>Description</Label>
            <TextField placeholder="Please enter optional description text." value={state.newDesc} style={{ minHeight: 160 }} multiline resizable={false} onChange={(ev, newValue) => {
                ev.preventDefault();
                setState({ ...state, newDesc: newValue ? newValue : "" })
            }} />
        </Stack>

        <Stack horizontal tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 8 } }}>
            <Stack grow />
            <PrimaryButton text="Create Issue" disabled={state.submitting ?? false} onClick={() => { onCreate(); }} />
            <DefaultButton text="Cancel" onClick={() => { onClose(); }} />
        </Stack>
    </Stack>;
};

export const AssociateExternalIssueModal: React.FC<{ issue: TestIssueType, statusContext: TestIssueContext, onClose: () => void, onAcknowledge?: (issue: TestIssueProxy) => void, useSkip?: boolean }> = ({ issue, statusContext, onClose, onAcknowledge, useSkip }) => {

    const [state, setState] = useState<{ error?: string, issueKey?: string, submitting?: boolean }>({ issueKey: issue.externalIssueKey });
    const [activeTab, setActiveTab] = useState<string>("associate");
    const { hordeClasses } = getHordeStyling();

    const externalIssueProvider = dashboard.externalIssueService?.name;

    const headerText = `${externalIssueProvider}: ${activeTab === "create" ? "Create New Issue" : "Associate Issue"}`;

    const close = () => {
        onClose();
    };

    // shared by the Associate tab (proxy commit) and the acknowledge-on-associate path; the Create tab persists
    // externalIssueKey server-side itself and must not call this
    const persistExternalIssueKey = async (key: string | undefined) => {

        state.submitting = true;
        setState({ ...state });

        try {

            issue.externalIssueKey = key;

            // stay submitting until accepted, a rejection keeps the staged key
            if (issue.isProxy) {
                if (!await issue.commit()) {
                    state.submitting = false;
                    state.error = `Failed to ${key === undefined ? "remove" : "save"} the association. The change is kept locally, retry to save it.`;
                    setState({ ...state });
                    return;
                }
            } else {
                let clash: string | undefined;
                const newIssue = await statusContext.acknowledgeIssue(issue as TestIssue, (_, message) => { clash = message });
                if (!newIssue) {
                    state.submitting = false;
                    state.error = "Failed to acknowledge the issue. The change is kept locally, retry to save it.";
                    setState({ ...state });
                    return;
                }
                if (!!clash) {
                    // their key may have been kept, so stay open on the message instead of reporting a save.
                    // onAcknowledge would remount the panel and take this modal with it, losing the message
                    state.submitting = false;
                    state.error = clash;
                    setState({ ...state });
                    return;
                }
                onAcknowledge?.(newIssue);
            }

            state.submitting = false;
            state.error = "";
            setState({ ...state });
            close();

        } catch (reason) {

            state.submitting = false;
            state.error = String(reason);
            setState({ ...state });
        }
    }

    const onSetExternalAssociation = async (remove?: boolean) => {

        let issueKey = state.issueKey?.trim();

        if (state.issueKey && state.issueKey.toLowerCase().startsWith("http")) {
            issueKey = "";
            try {
            const url = new URL(state.issueKey);
            if (url.pathname) {
                const path = url.pathname.split("/");
                if (path.length > 1) {
                    issueKey = path[path.length - 1];
                }
            }
            } catch {
                issueKey = "";
            }
        }

        // catch invalid issue key, tracking https://jira.it.epicgames.com/browse/UE-153911 for server side validation
        if (issueKey) {
            const issueKeyRegex = /^[A-Z]{2,}-\d+$/;
            if (!issueKey.match(issueKeyRegex)) {
            state.error = `Please provide a valid ${externalIssueProvider} issue key, for example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`;
            setState({ ...state });
            return;
            }
        }

        if (!remove && !issueKey) {
            state.error = `Please provide a valid ${externalIssueProvider} issue key, for example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`;
            setState({ ...state });
            return;
        }

        await persistExternalIssueKey(remove ? undefined : issueKey);
    }

    // the Create tab needs more room than the fixed Associate sizing, and grows with its own sub-views
    const width = activeTab === "create" ? 800 : 540;
    const pivotHeaderHeight = 44; // the Pivot tab strip, not accounted for by the pre-tabs Associate sizing
    const associateHeight = (state.error ? 250 : 210) + pivotHeaderHeight;
    const mainStyle: any = activeTab === "create"
        ? { padding: 8, width: width, hasBeenOpened: false, top: "24px", position: "absolute" }
        : { padding: 8, width: width, height: associateHeight, minHeight: associateHeight, hasBeenOpened: false, top: "24px", position: "absolute" };

    return <Modal className={hordeClasses.modal} isOpen={true} topOffsetFixed={true} styles={{ main: mainStyle }} onDismiss={() => { close() }}>
            <Stack horizontal styles={{ root: { padding: 8 } }}>
                <Stack.Item grow={2}>
                    <Text variant="mediumPlus">{headerText}</Text>
                </Stack.Item>
                <Stack.Item grow={0}>
                    <IconButton
                        iconProps={{ iconName: 'Cancel' }}
                        ariaLabel="Close popup modal"
                        onClick={() => { close(); }}
                    />
                </Stack.Item>
            </Stack>

            <Pivot selectedKey={activeTab} onLinkClick={(item) => setActiveTab(item?.props.itemKey ?? "associate")} styles={{ root: { paddingLeft: 8 } }}>
                <PivotItem headerText="Associate" itemKey="associate">

                    {!!state.error &&
                        <MessageBar
                            messageBarType={MessageBarType.error}
                            onDismiss={() => setState({...state, error: undefined})}
                            isMultiline={false}> {state.error} </MessageBar>
                    }

                    <Stack styles={{ root: { paddingLeft: 8, width: 500, paddingTop: 12 } }}>
                        <TextField label={`${externalIssueProvider} Issue Key`} placeholder={`Example: UE-12345 or ${dashboard.externalIssueService?.url}/browse/UE-12345`} autoComplete="off"
                            value={state.issueKey ?? ""}
                            onChange={(ev, newValue) => {
                                ev.preventDefault();
                                setState({ ...state, issueKey: newValue?.trim() ?? "" })
                            }} />
                    </Stack>

                    <Stack tokens={{ childrenGap: 16 }} styles={{ root: { paddingTop: 24, paddingLeft: 8, paddingBottom: 8 } }}>
                        <Stack horizontal>
                            <Stack>
                                {!!issue.externalIssueKey && <DefaultButton text="Remove" disabled={state.submitting} onClick={() => { onSetExternalAssociation(true); }} />}
                            </Stack>
                            <Stack grow />
                            <Stack>
                                <Stack horizontal tokens={{ childrenGap: 12 }} style={{ paddingRight: 24 }}>
                                    <PrimaryButton text="Associate" disabled={state.submitting ?? false} onClick={() => { onSetExternalAssociation(); }} />
                                    <DefaultButton text={useSkip? "Skip":"Cancel"} disabled={state.submitting} onClick={() => { close(); }} />
                                </Stack>
                            </Stack>
                        </Stack>
                    </Stack>
                </PivotItem>
                <PivotItem headerText="Create New Issue" itemKey="create" headerButtonProps={{ disabled: !!issue.externalIssueKey }}>
                    <CreateTestIssueTicketTab
                        issue={issue}
                        statusContext={statusContext}
                        onCreated={(key) => {
                            if (issue.isProxy) {
                                const proxy = issue as TestIssueProxy;
                                const snapshot = proxy.cloneIssue();
                                snapshot.externalIssueKey = key;
                                proxy.reload(snapshot);
                            }
                            setState({ ...state, issueKey: key });
                        }}
                        onClose={close}
                    />
                </PivotItem>
            </Pivot>
        </Modal>
}

export const getColumns = (status: TestIssueContext, onSelect?: (issues: TestIssueType[], context?: TestIssueContext, force?: boolean) => void) => {

    const columns: IColumn[] = [
        {
            key: 'status',
            name: 'Status',
            minWidth: 60,
            maxWidth: 90,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <Stack style={{paddingTop: 1}}><TestIssueStatus issue={issue} statusContext={status}/></Stack>
        },
        {
            key: 'issueKey',
            name: 'Issues',
            minWidth: 80,
            maxWidth: 100,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueDisplayName issue={issue} statusContext={status}/>
        },
        {
            key: 'details',
            name: 'Details',
            minWidth: 415,
            isResizable: true,
            isSorted: false,
            onRender: (issue: TestIssueType) => <Stack style={{paddingTop: 1}}><TestIssueSummary issue={issue} statusContext={status}/></Stack>
        },
        {
            key: 'links',
            name: '',
            minWidth: 40,
            maxWidth: 60,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueLinks issue={issue} statusContext={status} onSelect={onSelect}/>
        },
        {
            key: 'streams',
            name: 'Streams',
            minWidth: 90,
            maxWidth: 200,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssueStreams issue={issue} statusContext={status}/>
        },
        {
            key: 'platforms',
            name: 'Platforms',
            minWidth: 90,
            maxWidth: 200,
            isResizable: false,
            isSorted: false,
            onRender: (issue: TestIssueType) => <TestIssuePlatforms issue={issue} statusContext={status}/>
        },
    ];

    return columns;
}
