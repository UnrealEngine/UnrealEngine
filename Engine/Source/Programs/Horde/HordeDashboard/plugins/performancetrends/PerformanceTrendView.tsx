// Copyright Epic Games, Inc. All Rights Reserved.

import { Checkbox, Dialog, DialogType, DirectionalHint, Dropdown, IDropdownOption, Label, PrimaryButton, Spinner, SpinnerSize, Stack, TooltipHost } from "@fluentui/react"
import { observer } from "mobx-react-lite";
import React, { useEffect, useLayoutEffect, useMemo, useRef, useState } from "react";
import { getHordeStyling } from "horde/styles/Styles";
import { TopNav } from "horde/components/TopNav";
import { Breadcrumbs } from "horde/components/Breadcrumbs";
import { useWindowSize } from "horde/base/utilities/hooks";
import { Text } from '@fluentui/react';
import { TestProjectDropdownSingle } from "./components/TestProjectDropdownComponent";
import { runInAction } from "mobx";
import { CommitDropdownSingle } from "./components/CommitDropdownComponent";
import { MetricSelectionHandler } from "./components/LineGraphComponent";
import { MetricSummaryTypeDropdownSingle } from "./components/MetricSummaryTypeDropdownSingle";
import { PerformanceTrendUrlSync } from "./components/PerformanceTrendUrl";
import { PlatformDropdownMulti } from "./components/PlatformDropdownComponent";
import { StreamDropdownMulti } from "./components/StreamDropdownComponent";
import { TestIdentitiesTypeDropdownSingle } from "./components/TestIdentitiesTypeDropdownSingle";
import { TestTypeDropdownMulti } from "./components/TestTypeDropdownComponent";
import { ViewablePropertiesDropdown } from "./components/ViewablePropertiesDropdownComponent";
import { PerformanceTrendOptionsController } from "./filters/PerformanceTrendOptionsController";
import { PerformanceTrendOptionsDataHandler } from "./filters/PerformanceTrendOptionsDataHandler";
import { PerformanceTrendOptionsState } from "./filters/PerformanceTrendOptionsState";
import { GroupByOption, PerformanceTrendUIOptionsState } from "./filters/PerformanceTrendUIOptionsState";
import { KeyStatsData } from "./metrictypes/KeyStatsData";
import { MetricConstraint, NO_RESOLVE_TYPE_FOUND, MetricTypeRegistry, PerformanceTrendContext } from "./metrictypes/PerformanceTrendsTypes";
import { PerformanceTrendDataHandler, PerformanceTrendFilter } from "./PerformanceTrendsDataHandler";
import { decodeMetricTypeKey } from "./responses/FilterKeys";
import { IMetricViewGenerator, IMetricDetailedView, IMetricView } from "./viewgenerators/PerformanceTrendRenderTypes";

// #region -- Visual Components --

const DEFAULT_RENDER_COMPONENT_WIDTH = 900;
const DEFAULT_RENDER_COMPONENT_HEIGHT = 500;

function selectDataProviderAndViewGenerator(performanceTrendOptions: PerformanceTrendOptionsController): { dataProvider: PerformanceTrendDataHandler<MetricConstraint> | undefined, viewGenerator: IMetricViewGenerator<MetricConstraint> | undefined } {
    const metricType = performanceTrendOptions.state.publishedEnabledMetricSummaryTypes.length === 0 ? NO_RESOLVE_TYPE_FOUND : decodeMetricTypeKey(performanceTrendOptions.state.publishedEnabledMetricSummaryTypes[0])?.summaryType ?? NO_RESOLVE_TYPE_FOUND;

    return MetricTypeRegistry.get(metricType);
}

const PerformanceTrendSidebar: React.FC<{ performanceTrendOptions: PerformanceTrendOptionsController }> = observer(function ConstructPerformanceTrendsSidebar({ performanceTrendOptions: performanceTrendOptions }) {
    const { hordeClasses, modeColors } = getHordeStyling();

    // #region -- UI Controls --

    const [curveGraphLine, setCurveGraphLine] = useState(() => performanceTrendOptions.uiState.curveGraphLine)
    const [groupByOption, setGroupByOption] = useState<GroupByOption>(() => performanceTrendOptions.uiState.groupByOption);
    const { dataProvider, viewGenerator } = selectDataProviderAndViewGenerator(performanceTrendOptions);

    const groupByOptions: IDropdownOption<GroupByOption>[] = [
        { key: 'platform', text: 'Platform', data: 'platform' },
        { key: 'stream', text: 'Stream', data: 'stream' },
        { key: 'testType', text: 'Test Type', data: 'testType' },
        { key: 'platform+stream', text: 'Platform + Stream', data: 'platform+stream' },
        { key: 'platform+testType', text: 'Platform + Test Type', data: 'platform+testType' },
        { key: 'stream+testType', text: 'Stream + Test Type', data: 'stream+testType' },
        { key: 'platform+stream+testType', text: 'Platform + Stream + Test Type', data: 'platform+stream+testType' },
    ];

    const updateCurveGraphLine = (isChecked) => {
        setCurveGraphLine(isChecked);
        performanceTrendOptions.setCurveGraphLine(isChecked);
    }

    const updateGroupByOption = (option: GroupByOption) => {
        setGroupByOption(option);
        performanceTrendOptions.setGroupByOption(option);
    }

    useEffect(() => {
        setCurveGraphLine(performanceTrendOptions.uiState.curveGraphLine);
    }, [performanceTrendOptions.uiState.curveGraphLine]);

    useEffect(() => {
        setGroupByOption(performanceTrendOptions.uiState.groupByOption);
    }, [performanceTrendOptions.uiState.groupByOption]);

    // #endregion -- UI Controls --

    return (
        <Stack style={{ minWidth: 375, maxWidth: 500, paddingRight: 18 }}>
            <Stack className={hordeClasses.modal} tokens={{ childrenGap: 12 }}>
                <Stack
                    styles={{
                        root: {
                            border: `1px solid ${modeColors.content}`,
                            borderRadius: 4,
                            padding: 8,
                        },
                    }}
                >
                    <Stack style={{ paddingTop: 0, paddingBottom: 4 }}>
                        <Label>Performance Trend Filters</Label>
                    </Stack>
                    <Stack
                        tokens={{ childrenGap: 12 }}
                        styles={{
                            root: {
                                border: `1px solid ${modeColors.content}`,
                                borderRadius: 4,
                                padding: 8,
                            },
                        }}>
                        <TestProjectDropdownSingle handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <TestIdentitiesTypeDropdownSingle handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <MetricSummaryTypeDropdownSingle handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <TestTypeDropdownMulti handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <StreamDropdownMulti handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <PlatformDropdownMulti handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <CommitDropdownSingle handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <TooltipHost content={
                            <Stack style={{ maxWidth: 300 }}>
                                <Stack>
                                    Clears the current Project / Test Identity / Summary Type/ Commit Range selection.
                                </Stack>
                            </Stack>
                        }
                            calloutProps={{
                                directionalHint: DirectionalHint.rightCenter
                            }}
                        >
                            <PrimaryButton text="Clear" onClick={() => {
                                runInAction(() => {
                                    performanceTrendOptions.getTransactionSession().clearAll();
                                    optionsHandler.reset();
                                    performanceTrendOptions.commitTransactionSession();
                                });
                            }} />
                        </TooltipHost>
                    </Stack>
                    <Stack
                        styles={{
                            root: {
                                border: `1px solid ${modeColors.content}`,
                                borderRadius: 4,
                                padding: 8,
                            },
                        }}>
                        <Stack style={{ paddingTop: 0, paddingBottom: 4 }}>
                            <Label>Options</Label>
                        </Stack>
                        <ViewablePropertiesDropdown viewGenerator={viewGenerator} handler={optionsHandler} performanceTrendOptions={performanceTrendOptions} />
                        <TooltipHost content={
                            <div style={{ maxWidth: 300 }}>
                                <div>
                                    Draw line graphs with curve-interpolated lines.
                                </div>
                            </div>
                        }
                            calloutProps={{
                                directionalHint: DirectionalHint.rightCenter
                            }}
                        >
                            <Checkbox
                                label="Curved Lines"
                                checked={curveGraphLine}
                                onChange={(_, isChecked) => updateCurveGraphLine(!!isChecked)}
                            />
                        </TooltipHost>
                        <TooltipHost content={
                            <div style={{ maxWidth: 300 }}>
                                <div>
                                    Group graph series by the selected dimensions.
                                </div>
                            </div>
                        }
                            calloutProps={{
                                directionalHint: DirectionalHint.rightCenter
                            }}
                        >
                            <Dropdown
                                label="Group By"
                                selectedKey={groupByOption}
                                options={groupByOptions}
                                onChange={(_, option) => {
                                    if (option?.data) {
                                        updateGroupByOption(option.data);
                                    }
                                }}
                            />
                        </TooltipHost>
                    </Stack>
                </Stack>
            </Stack>
        </Stack>
    )
});

interface AnalyticsGraphClusterProps {
    dataProvider: PerformanceTrendDataHandler<MetricConstraint>;
    viewGenerator: IMetricViewGenerator<MetricConstraint>;
    performanceTrendOptions: PerformanceTrendOptionsController;
    selectionHandler?: MetricSelectionHandler<PerformanceTrendContext>;
}

type MetricDetailModalProps = {
    context: PerformanceTrendContext[];
    performanceTrendOptions: PerformanceTrendOptionsController;
    viewGenerator: IMetricViewGenerator<MetricConstraint>;
    onDismiss: () => void;
};

const MetricDetailModal: React.FC<MetricDetailModalProps> = ({ context, performanceTrendOptions, viewGenerator, onDismiss }) => {
    const view: IMetricDetailedView = useMemo(() => viewGenerator.getSelectedDetailView(context, performanceTrendOptions.uiState), [context, viewGenerator, performanceTrendOptions.uiOptionsChangeVersion]);
    const Render = view.Render;
    return (
        <Dialog
            modalProps={{
                isBlocking: false,
                topOffsetFixed: true,
                styles: {
                    root: {
                        selectors: {
                            ".ms-Dialog-title": {
                                paddingTop: '24px',
                                paddingLeft: '32px'
                            }
                        }
                    }
                }
            }}
            onDismiss={onDismiss}
            hidden={false}
            minWidth={1200}
            dialogContentProps={{
                type: DialogType.close,
                onDismiss: onDismiss,
                title: "Metric Detail",
            }}>
            <Stack tokens={{ childrenGap: 8 }}>
                <Render
                    width={DEFAULT_RENDER_COMPONENT_WIDTH}
                    height={DEFAULT_RENDER_COMPONENT_HEIGHT}
                />
            </Stack>
        </Dialog >
    );
};

const AnalyticsGraphCluster: React.FC<AnalyticsGraphClusterProps> = observer(({ dataProvider, viewGenerator, performanceTrendOptions, selectionHandler }) => {
    const containerRef = useRef<HTMLDivElement>(null);
    const [containerWidth, setContainerWidth] = useState(0);

    useLayoutEffect(() => {
        if (!containerRef.current) return;

        const resizeObserver = new ResizeObserver((entries) => {
            for (const entry of entries) {
                const newWidth = entry.contentRect.width;
                // Only update if width changed by more than 1px to prevent flickering
                // from sub-pixel layout shifts during tooltip interactions
                setContainerWidth(prev => {
                    return Math.abs(prev - newWidth) > 1 ? newWidth : prev
                }
                );
            }
        });

        resizeObserver.observe(containerRef.current);
        return () => resizeObserver.disconnect();
    }, []);

    // Note: this is by design where we are monitoring data, the ui options change version.
    // The rationale is as follows:
    //  - This is a primary extension point for licensees to add new view generators
    //  - We never know what downstream view generators will have as a UI requirement (this struct will evolve, and implement new options)
    //  - We do not know if it will be observed properly (derived components in getViews() impl may not be observed, as an example)
    //  - Any closures within the getViews delegate (where observed views are modulated) outside of the observable section will un-observe parameters
    //  - This is the safest way to guarantee that we perform a redraw
    const views: IMetricView[] = useMemo(() => viewGenerator.getViews(dataProvider.data, performanceTrendOptions.uiState, selectionHandler), [viewGenerator, dataProvider.data, performanceTrendOptions.uiOptionsChangeVersion]);

    const columnWidth = containerWidth ? Math.floor((containerWidth - 12) / 2) : 300;

    return (
        <div ref={containerRef} style={{ width: "100%" }}>
            <Stack horizontal wrap tokens={{ childrenGap: 12 }}>
                {views.map((view, index) => (
                    <Stack key={`${KeyStatsData.name}${index}`} styles={{ root: { width: columnWidth, minWidth: 600 } }}>
                        <view.Render width={columnWidth} height={DEFAULT_RENDER_COMPONENT_HEIGHT} />
                    </Stack>
                ))}
            </Stack>
        </div>
    );
});

const PerformanceTrendComponent: React.FC<{ performanceTrendOptions: PerformanceTrendOptionsController, filter: PerformanceTrendFilter }> = observer(({ performanceTrendOptions, filter }) => {
    const { hordeClasses, modeColors } = getHordeStyling();
    const [selectedMetric, setSelectedMetric] = useState<PerformanceTrendContext[] | null>(null);
    const { dataProvider, viewGenerator } = selectDataProviderAndViewGenerator(performanceTrendOptions);

    const handleMetricSelection: MetricSelectionHandler<PerformanceTrendContext> = (context) => {
        setSelectedMetric(context);
    };

    useEffect(() => {
        if (dataProvider) {
            dataProvider.setFilter(filter);
        }
    }, [filter, dataProvider]);

    if (!viewGenerator || !dataProvider) {
        return null;
    }

    if (dataProvider.querying) {
        return <Spinner style={{ paddingTop: 16 }} size={SpinnerSize.large} />;
    }

    return dataProvider.data.length === 0 ? (
        <Text
            variant="medium"
            styles={{ root: { paddingTop: 16, color: modeColors.textSecondary } }}
        >
            No data available for the selected filters.
        </Text>) : (
        <Stack styles={{ root: { width: "100%" } }} tokens={{ childrenGap: 24 }}>
            {selectedMetric && (<MetricDetailModal context={selectedMetric} viewGenerator={viewGenerator} performanceTrendOptions={performanceTrendOptions} onDismiss={() => setSelectedMetric(null)} />)}
            <AnalyticsGraphCluster dataProvider={dataProvider} viewGenerator={viewGenerator} performanceTrendOptions={performanceTrendOptionsController} selectionHandler={handleMetricSelection} />
            <Stack></Stack>
            {/*<CSVTable dataProvider={dataProvider} columnProvider={dataProvider} />*/}
        </Stack>
    );
});

/**
 * Horde Performance Trends view.
 * @returns React component.
 */
export const PerformanceTrendsView: React.FC = observer(() => {
    const { hordeClasses, modeColors } = getHordeStyling();
    const windowSize = useWindowSize();

    const filter: PerformanceTrendFilter = useMemo(() => {
        return {
            testProjects: performanceTrendOptionsState.publishedEnabledProjectKeys,
            testIdentities: performanceTrendOptionsState.publishedEnabledTestIdentityKeys,
            testTypes: performanceTrendOptionsState.publishedEnabledTestTypeKeys,
            metricTypes: performanceTrendOptionsState.publishedEnabledMetricSummaryTypes,
            streams: performanceTrendOptionsState.publishedEnabledStreamKeys,
            platforms: performanceTrendOptionsState.publishedEnabledPlatforms,
            startCommit: performanceTrendOptionsState.publishedEnabledStartCommit,
            endCommit: performanceTrendOptionsState.publishedEnabledEndCommit
        };
    }, [
        performanceTrendOptionsState.publishedEnabledProjectKeys,
        performanceTrendOptionsState.publishedEnabledTestIdentityKeys,
        performanceTrendOptionsState.publishedEnabledTestTypeKeys,
        performanceTrendOptionsState.publishedEnabledMetricSummaryTypes,
        performanceTrendOptionsState.publishedEnabledStreamKeys,
        performanceTrendOptionsState.publishedEnabledPlatforms,
        performanceTrendOptionsState.publishedEnabledStartCommit,
        performanceTrendOptionsState.publishedEnabledEndCommit
    ]);

    return (
        <Stack className={hordeClasses.horde}>
            <PerformanceTrendUrlSync buildHealthController={performanceTrendOptionsController} handler={optionsHandler} />
            <TopNav />
            <Breadcrumbs items={[{ text: 'Performance Trends' }]} />
            <Stack horizontal>
                <div key={`windowsize_performance_trends_view_${windowSize.width}_${windowSize.height}`} style={{ width: 0, flexShrink: 0, backgroundColor: modeColors.background }} />
                <Stack horizontalAlign="center" grow styles={{ root: { width: "100%", padding: 12, backgroundColor: modeColors.background } }}>
                    <Stack styles={{ root: { width: "100%" } }}>
                        <Stack horizontal styles={{ root: { minHeight: '85vh', maxHeight: '85vh' } }} >
                            <PerformanceTrendSidebar performanceTrendOptions={performanceTrendOptionsController} />
                            <Stack id="parent-performance-trends" styles={{
                                root: {
                                    overflowX: "hidden",
                                    overflowY: "auto",
                                    minWidth: 0,
                                    position: "relative",
                                    border: `${modeColors.content} solid 2px`,
                                    display: "flex",
                                    flexDirection: "column",
                                    flex: 1,
                                }
                            }}>
                                <PerformanceTrendComponent performanceTrendOptions={performanceTrendOptionsController} filter={filter} />
                            </Stack>
                        </Stack>
                    </Stack>
                </Stack>
            </Stack>
        </Stack>
    )
});

// #endregion -- Visual Components --

// #region -- Module Scoped Variables --

const performanceTrendOptionsState = new PerformanceTrendOptionsState();
const performanceTrendUIOptionsState = new PerformanceTrendUIOptionsState();
const performanceTrendOptionsController = new PerformanceTrendOptionsController(performanceTrendOptionsState, performanceTrendUIOptionsState);
const optionsHandler = new PerformanceTrendOptionsDataHandler(performanceTrendOptionsState, performanceTrendOptionsController);

// #endregion -- Module Scoped Variables --