// Copyright Epic Games, Inc. All Rights Reserved.

import { Checkbox, ComboBox, DirectionalHint, Dropdown, DropdownMenuItemType, IDropdownOption, IDropdownProps, ISelectableOption, Label, SearchBox, Stack, TooltipHost } from "@fluentui/react";
import { GetProjectResponse, GetStreamResponse } from "horde/backend/Api";
import { observer } from "mobx-react-lite";
import { useCallback, useEffect, useMemo, useRef, useState } from "react";
import { useLocation, useNavigate } from "react-router";
import { useWindowSize } from "../../base/utilities/hooks";
import { getHordeStyling } from "../../styles/Styles";
import { Breadcrumbs } from "../Breadcrumbs";
import { TopNav } from "../TopNav";
import { StepOutcomeView } from "../buildhealth/stepoutcome/StepOutcome";
import { BuildHealthDataHandler, DataHandlerRefreshRequest, expandRefreshRequest } from "./BuildHealthDataHandler";
import { KEY_SEPARATOR, PARAMETER_KEY_PREFIX, StepRefData, TemplateRefData } from "./BuildHealthDataTypes";
import { BuildHealthOptionsController, BuildHealthOptionsState, BuildHealthUIOptionsState, JobHistoryTimeSpans, loadBuildHealthOptionsFromParams, parseBuildHealthQueryParams, TimeSpan } from "./BuildHealthOptions";
import { encodeStepKey, encodeTemplateKey } from "./BuildHealthUtilities";
import { stepOutcomeTableClasses } from "./stepoutcome/StepOutcomeSharedUIComponents";

// #region -- Dropdown Components --

// #region -- Dropdown Data Types --

type BuildHealthOptionData = {
    id: string,
    text: string,
    group?: string
}

type BuildHealthOptionList = {
    items: BuildHealthOptionData[]
    label: string,
    toolTip: string
}

// #endregion -- Dropdown Data Types --

// #region -- Base Combobox Components --

interface ISearchableDropdownProps extends IDropdownProps {
    onSearchValueChanged?: (searchValue: string) => void;
}

const SearchableDropdown: React.FC<ISearchableDropdownProps> = (props) => {
    const { onSearchValueChanged, ...dropdownProps } = props;

    // Add dummy search header
    const getOptions = (): IDropdownOption[] => [
        { key: 'search', text: '', itemType: 2 },
        ...dropdownProps.options,
    ];

    const onRenderOption = (
        option?: ISelectableOption,
        defaultRender?: (props?: ISelectableOption) => JSX.Element | null,
    ): JSX.Element | null => {
        if (!option) return null;

        // Render SearchBox for dummy header
        if (option.key === 'search') {
            return (
                <SearchBox
                    placeholder="Filter options"
                    autoFocus
                    onChange={(ev, newValue) => onSearchValueChanged?.(newValue || '')}
                    onClear={() => onSearchValueChanged?.('')}
                    styles={{ root: { margin: '8px', width: 'calc(100% - 16px)' } }}
                    onKeyDown={(ev) => {
                        if (ev.key === 'Enter' || ev.key === 'Escape') ev.stopPropagation();
                    }}
                />
            );
        }

        // Use custom or default rendering for options
        return dropdownProps.onRenderOption ? dropdownProps.onRenderOption(option, defaultRender) : defaultRender?.(option) ?? null;
    };

    return (
        <Dropdown
            {...dropdownProps}
            options={getOptions()}
            onRenderOption={onRenderOption}
            calloutProps={{
                directionalHint: DirectionalHint.rightCenter,
                styles: { calloutMain: { width: 500, minWidth: 500 } },
            }}
        />
    );
};


// #endregion -- Base Combobox Components --

// #region -- Base Dropdown Components --

/**
 * React Component that is a single select drop down.
 * @returns React Component.
 */
const BasicListParameter: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController, param: BuildHealthOptionList, disabled?: boolean, selectedKey?: string, request: DataHandlerRefreshRequest, onChange: (option: IDropdownOption<BuildHealthOptionData>) => void }> = function ConstructBasicListParamater({ param, buildHealthOptions, selectedKey, request, onChange }) {
    const key = `${PARAMETER_KEY_PREFIX}${KEY_SEPARATOR}${param.label}`;
    const changeVersion = buildHealthOptions.optionsChangeVersion;
    const doptions: IDropdownOption<BuildHealthOptionData>[] = [];

    param.items.forEach((item) => {
        doptions.push({
            key: item.id,
            text: item.text,
        });
    });

    return (<Dropdown id={changeVersion.toString() + key}
        key={key}
        label={param.label}
        placeholder={"Select option"}
        options={doptions}
        selectedKey={selectedKey}
        dropdownWidth={200}
        styles={{ dropdown: { width: 300 } }}
        calloutProps={{
            directionalHint: DirectionalHint.rightCenter
        }}
        onChange={(_ev, option) => {
            let castedOption = option as IDropdownOption<BuildHealthOptionData>;
            if (!castedOption) {
                return;
            }
            onChange(castedOption as IDropdownOption<BuildHealthOptionData>);
        }}
        onDismiss={() => {
            handler.requestHierarchicalRefresh(request);
            buildHealthOptions.synchronizeDerivedKeys();
        }}
    />);
};

/**
 * React Component that is a multi select drop down.
 * @returns React Component.
 */
const MultiListParameter: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController, param: BuildHealthOptionList, disabled?: boolean, selectedKeys: string[], request: DataHandlerRefreshRequest, onChange: (option: IDropdownOption<BuildHealthOptionData>) => void }> = function ConstructMultilistParamter({ param, buildHealthOptions, disabled, selectedKeys, request, onChange }) {
    const [filterText, setFilterText] = useState("");
    const changeVersion = buildHealthOptions.optionsChangeVersion;
    const key = `${PARAMETER_KEY_PREFIX}${KEY_SEPARATOR}${param.label}`;
    const gset: Set<string> = new Set();

    param.items.forEach(item => {
        if (!item.group) {
            item.group = "__nogroup";
        }
        if (item.group) {
            gset.add(item.group);
        }
    });

    // #region -- Data Memos --

    const doptions = useMemo(() => {
        const gset: Set<string> = new Set();

        param.items.forEach(item => gset.add(item.group ?? "__nogroup"));

        const groups = Array.from(gset).sort((a, b) => a.localeCompare(b));

        const options: IDropdownOption<BuildHealthOptionData>[] = [];

        groups.forEach(group => {
            if (group !== "__nogroup") {
                options.push({
                    key: `group_${group}`,
                    text: group,
                    itemType: DropdownMenuItemType.Header,
                });
            }
            param.items.forEach(item => {
                if ((item.group ?? "__nogroup") === group) {
                    options.push({
                        key: item.id,
                        text: item.text,
                        data: item,
                        selected: selectedKeys.includes(item.id),
                    });
                }
            });
        });

        return options;
    }, [param.items, selectedKeys]);

    // #endregion -- Data Memos --

    const filteredOptions = doptions.filter((option) => {
        if (option.itemType === DropdownMenuItemType.Header) return true;
        if (!filterText) return true;
        return option.text.toLowerCase().includes(filterText.toLowerCase());
    });

    // #region -- Dropdown Callbacks --

    const onRenderOption = useCallback(
        (option?: ISelectableOption) => {
            if (!option) return null;

            if (option.itemType === DropdownMenuItemType.Header) {
                return <div style={{ fontWeight: "bold", padding: "4px 8px" }}>{option.text}</div>;
            }

            return (
                <TooltipHost key={`tooltip_${option.text}`} content={
                    <div>
                        <Stack>
                            <Label>{(option as IDropdownOption<BuildHealthOptionData>).data?.group}</Label>
                        </Stack>
                        <Stack>
                            {option.text}
                        </Stack>
                    </div>
                }
                    directionalHint={DirectionalHint.rightCenter}
                    calloutProps={{
                        styles: {
                            root: { maxWidth: 800 }
                        }
                    }}
                >
                    <div style={{ padding: "4px 8px" }}>{option.text}</div>
                </TooltipHost>
            );
        }, []);

    const handleDropdownChange = useCallback((_ev, option) => {
        if (option && option.itemType !== DropdownMenuItemType.Header) {
            onChange(option);
        }

    }, [onChange]);

    const handleMenuDismiss = useCallback(() => {
        setFilterText("");
        handler.requestHierarchicalRefresh(request);
        buildHealthOptions.synchronizeDerivedKeys();
    }, [request, buildHealthOptions]);

    // #endregion -- Dropdown Callbacks --

    return (
        <SearchableDropdown
            id={changeVersion.toString() + key}
            key={key}
            placeholder={param.label}
            options={filteredOptions}
            multiSelect
            selectedKeys={selectedKeys}
            onChange={handleDropdownChange}
            onDismiss={handleMenuDismiss}
            onSearchValueChanged={setFilterText}
            onRenderOption={onRenderOption}
            styles={{
                dropdown: { width: 300, maxWidth: 900 },
            }}
            disabled={disabled}
        />
    );
};

// #endregion -- Base Dropdown Components --

// #region -- Option Specific Dropdown Components --

const ProjectDropdownSingle: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController }> = observer(function ConstructProjectDropdownSingle({ handler, buildHealthOptions }) {
    const projectDropdownParams: BuildHealthOptionList = {
        label: "",
        items: [
        ],
        toolTip: "Select an option from the dropdown."
    };
    projectDropdownParams.items = handler.projectsData.map((project: GetProjectResponse) => {
        let listParam: BuildHealthOptionData = {
            id: `${project.id}`,
            text: project.name,
        };

        return listParam;
    }).sort((a, b) => a.text.localeCompare(b.text));

    let selectedProjectKey = Object.keys(buildHealthOptions.state.enabledProjects)[0] ?? undefined;

    // Note: This may look odd, but there is really no reason to force a full hierarchy of project refresh; we just want to pulse streams
    let request: DataHandlerRefreshRequest = expandRefreshRequest({ streams: true });

    return (
        <Stack>
            <Label>Project</Label>
            <BasicListParameter handler={handler} buildHealthOptions={buildHealthOptions} param={projectDropdownParams} selectedKey={selectedProjectKey} request={request} onChange={(option: IDropdownOption<BuildHealthOptionData>) => {
                const key = option.key as string;
                buildHealthOptions.toggleSingleProject(key, option.text);
            }} />
        </Stack>
    );
});

const StreamDropdown: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController }> = observer(function ConstructProjectDropdown({ handler, buildHealthOptions }) {
    const streamDropdownParams: BuildHealthOptionList = {
        label: "Select Stream(s)",
        items: [
        ],
        toolTip: "Select an option from the dropdown."
    };

    streamDropdownParams.items = handler.streamsData.map((stream: GetStreamResponse) => {
        let listParam: BuildHealthOptionData = {
            id: stream.id,
            text: stream.name,
            group: stream.projectId,
        };
        return listParam;
    }).sort((a, b) => a.text.localeCompare(b.text));

    let selectedStreamKeys: string[] = Object.keys(buildHealthOptions.state.enabledStreams);
    let request: DataHandlerRefreshRequest = expandRefreshRequest({ streams: true });

    return streamDropdownParams.items.length > 0 && (
        <Stack>
            <Label>Stream(s)</Label>
            <MultiListParameter handler={handler} buildHealthOptions={buildHealthOptions} param={streamDropdownParams} selectedKeys={selectedStreamKeys} request={request} onChange={(option: IDropdownOption<BuildHealthOptionData>) => {
                const key = option.key as string;
                const isSelected = !!option.selected;

                buildHealthOptions.toggleStream(key, option.text, isSelected);
            }} />
        </Stack>
    );
});

const TemplateDropdown: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController }> = observer(function ConstructProjectDropdown({ handler, buildHealthOptions }) {
    const templateDropdownParams: BuildHealthOptionList = {
        label: "Select Template(s)",
        items: [
        ],
        toolTip: "Select an option from the dropdown."
    };

    templateDropdownParams.items = handler.templatesData.map((template: TemplateRefData) => {
        let listParam: BuildHealthOptionData = {
            id: encodeTemplateKey(template),
            text: template.name,
            group: template.streamId,
        };
        return listParam;
    }).sort((a, b) => a.text.localeCompare(b.text));

    let selectedTemplateKeys: string[] = Object.keys(buildHealthOptions.state.enabledTemplates);
    let request: DataHandlerRefreshRequest = expandRefreshRequest({ jobs: true });

    return templateDropdownParams.items.length > 0 && (
        <Stack id={`job_dropdown`}>
            <Label>Template(s)</Label>
            <MultiListParameter handler={handler} buildHealthOptions={buildHealthOptions} param={templateDropdownParams} selectedKeys={selectedTemplateKeys} request={request} onChange={(option: IDropdownOption<BuildHealthOptionData>) => {
                const key = option.key as string;
                const isSelected = !!option.selected;

                buildHealthOptions.toggleTemplate(key, option.text, isSelected);
            }} />
        </Stack>
    );
});

const StepDropdown: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController }> = observer(function ConstructProjectDropdown({ handler, buildHealthOptions }) {
    const stepDropdownParams: BuildHealthOptionList = {
        label: "Select Step(s)",
        items: [
        ],
        toolTip: "Select an option from the dropdown."
    };

    stepDropdownParams.items = handler.stepData.map((step: StepRefData) => {
        let listParam: BuildHealthOptionData = {
            id: encodeStepKey(step),
            text: step.name,
            group: `${step.streamId} - ${step.templateId}`
        };
        return listParam;
    }).sort((a, b) => a.text.localeCompare(b.text));

    let selectedStepKeys: string[] = Object.keys(buildHealthOptions.state.enabledSteps);
    let request: DataHandlerRefreshRequest = { steps: true };

    return stepDropdownParams.items.length > 0 && (
        <Stack id={`step_dropdown`}>
            <Label>Step(s)</Label>
            <MultiListParameter handler={handler} buildHealthOptions={buildHealthOptions} param={stepDropdownParams} selectedKeys={selectedStepKeys} request={request} onChange={(option: IDropdownOption<BuildHealthOptionData>) => {
                const key = option.key as string;
                const isSelected = !!option.selected;

                buildHealthOptions.toggleStep(key, option.text, isSelected);
            }} />
        </Stack>
    );
});

// #endregion -- Option Specific Dropdown Components --

// #endregion -- Dropdown Components --

// #region -- Primary View Components --

/**
 * React Component used to manage the URL query params, and refresh it based on build health options. This is separate from the main component to scope rerenders to solely this component.
 * @returns React Component.
 */
const BuildHealthUrlSync: React.FC<{ buildHealthController: BuildHealthOptionsController }> = function ConstrucBuildHealthSidebar({ buildHealthController }) {
    const location = useLocation();
    const navigate = useNavigate();
    const controllerRef = useRef(buildHealthController);

    useEffect(() => {
        const initializeFromUrl = async () => {
            const params = parseBuildHealthQueryParams(location);
            await loadBuildHealthOptionsFromParams(params, controllerRef.current, handler);
        };

        initializeFromUrl();
    },
    // eslint-disable-next-line react-hooks/exhaustive-deps -- location is a special global in this case.
    []);

    useEffect(() => {
        const desiredSearch = controllerRef.current.toNavigationQuery().toString();
        if (desiredSearch && location.search !== `?${desiredSearch}`) {
            navigate(`${location.pathname}?${desiredSearch}`, { replace: true });
        }
    }, [navigate, buildHealthController.optionsChangeVersion, location.pathname, location.search]);

    return null;
};

/**
 * React Component that represents the Build Health sidebar. All filters are present here.
 * @returns React Component.
 */
const BuildHealthSidebar: React.FC<{ handler: BuildHealthDataHandler, buildHealthOptions: BuildHealthOptionsController }> = function ConstrucBuildHealthSidebar({ handler, buildHealthOptions }) {
    const { hordeClasses, modeColors } = getHordeStyling();
    const [timeSpanKey, setTimeSpanKey] = useState(() => buildHealthOptions.state.jobHistoryTimeSpan.key);
    const [includePreflight, setIncludePreflight] = useState(() => buildHealthOptions.state.includePreflight)

    // #region -- Visual Options -- 

    const [hideDateAnchors, setHideDateAnchors] = useState(() => buildHealthOptions.uiState.includeDateAnchors)
    const [skippedAsRed, setSkippedAsRed] = useState(() => buildHealthOptions.uiState.skippedIsFailure)
    const [warningsAsSummarySuccess, setWarningsAsSummarySuccess] = useState(() => buildHealthOptions.uiState.warningsAsSummarySuccess)

    // #ednregion -- Visual Options --

    // #region -- Property Callbacks --

    const updateJobHistoryTimeSpan = (_ev, option) => {
        const select = option as TimeSpan;
        setTimeSpanKey(select.key);
        buildHealthOptions.setJobHistoryTimeSpan(select);
    };

    const updateIncludePreflight = (isChecked) => {
        setIncludePreflight(isChecked);
        buildHealthOptions.setIncludePreflight(isChecked);
    }

    const updateIncludeDateAnchors = (isChecked) => {
        setHideDateAnchors(isChecked);
        buildHealthOptions.setHideDateAnchors(isChecked);
    }

    const updateSkippedIsFailure = (isChecked) => {
        setSkippedAsRed(isChecked);
        buildHealthOptions.setSkippedIsFailure(isChecked);
    }

    const updateWarningsAsSummarySuccess = (isChecked) => {
        setWarningsAsSummarySuccess(isChecked);
        buildHealthOptions.setWarningsAsSummarySuccess(isChecked);
    }

    // #endregion -- Property Callbacks --

    // #region -- Property Use Effects --

    useEffect(() => {
        setTimeSpanKey(buildHealthOptions.state.jobHistoryTimeSpan.key);
    }, [buildHealthOptions.state.jobHistoryTimeSpan.key]);

    useEffect(() => {
        setIncludePreflight(buildHealthOptions.state.includePreflight);
    }, [buildHealthOptions.state.includePreflight]);

    useEffect(() => {
        setHideDateAnchors(buildHealthOptions.uiState.includeDateAnchors);
    }, [buildHealthOptions.uiState.includeDateAnchors]);

    useEffect(() => {
        setSkippedAsRed(buildHealthOptions.uiState.skippedIsFailure);
    }, [buildHealthOptions.uiState.skippedIsFailure]);

    useEffect(() => {
        setWarningsAsSummarySuccess(buildHealthOptions.uiState.warningsAsSummarySuccess);
    }, [buildHealthOptions.uiState.warningsAsSummarySuccess]);

    // #endregion -- Property Use Effects --

    let timeComboWidth = 150;

    return (
        <Stack style={{ minWidth: 300, maxWidth: 450, paddingRight: 18 }}>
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
                        <Label>Step Outcome Filters</Label>
                    </Stack>
                    <ProjectDropdownSingle handler={handler} buildHealthOptions={buildHealthOptions} />
                    <StreamDropdown handler={handler} buildHealthOptions={buildHealthOptions} />
                    <TemplateDropdown handler={handler} buildHealthOptions={buildHealthOptions} />
                    <StepDropdown handler={handler} buildHealthOptions={buildHealthOptions} />
                    <Stack>
                        <TooltipHost content="Adjust the historical job history time span."
                            calloutProps={{
                                directionalHint: DirectionalHint.rightCenter
                            }}
                        >
                            <Label>Jobs Since:</Label>
                        </TooltipHost>
                        <ComboBox
                            styles={{ root: { width: timeComboWidth } }}
                            options={JobHistoryTimeSpans}
                            selectedKey={timeSpanKey}
                            onChange={(ev, option, index, value) => {
                                updateJobHistoryTimeSpan(ev, option);
                                buildHealthOptions.synchronizeDerivedKeys();
                            }}
                        />
                        <TooltipHost content={
                            <div style={{ maxWidth: 300 }}>
                                <div>
                                    Include presubmits in the job history results, or not.
                                </div>
                            </div>
                        }
                            calloutProps={{
                                directionalHint: DirectionalHint.rightCenter
                            }}
                        >
                            <Checkbox
                                label="Include presubmits"
                                checked={includePreflight}
                                onChange={(_, isChecked) => updateIncludePreflight(!!isChecked)}
                            />
                        </TooltipHost>
                    </Stack>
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
                        <Label>Step Outcome Visual Options</Label>
                    </Stack>
                    <TooltipHost content={
                        <div style={{ maxWidth: 300 }}>
                            <div>
                                Include change submit date anchors in the header to separate changes.
                            </div>
                        </div>
                    }
                        calloutProps={{
                            directionalHint: DirectionalHint.rightCenter
                        }}
                    >
                        <Checkbox
                            label="Use date anchors"
                            checked={hideDateAnchors}
                            onChange={(_, isChecked) => updateIncludeDateAnchors(!!isChecked)}
                        />
                    </TooltipHost>
                    <TooltipHost content={
                        <div style={{ maxWidth: 300 }}>
                            <div>
                                Skipped steps (due to dependency failures) render the same as failures.
                            </div>
                        </div>
                    }
                        calloutProps={{
                            directionalHint: DirectionalHint.rightCenter
                        }}
                    >
                        <Checkbox
                            label="Skipped is failure"
                            checked={skippedAsRed}
                            onChange={(_, isChecked) => updateSkippedIsFailure(!!isChecked)}
                        />
                    </TooltipHost>
                    <TooltipHost content={
                        <div style={{ maxWidth: 300 }}>
                            <div>
                                Warnings are considered success in succes/failure ratio for summary.
                            </div>
                        </div>
                    }
                        calloutProps={{
                            directionalHint: DirectionalHint.rightCenter
                        }}
                    >
                        <Checkbox
                            label="Warnings as summary success"
                            checked={warningsAsSummarySuccess}
                            onChange={(_, isChecked) => updateWarningsAsSummarySuccess(!!isChecked)}
                        />
                    </TooltipHost>
                </Stack>
            </Stack>
        </Stack>
    );
};

/**
 * React Component representing the entire Build Health view.
 * @returns React Component.
 */
export const BuildHealthView: React.FC = observer(function ConstructBuildHealthView() {
    const windowSize = useWindowSize();
    const { hordeClasses, modeColors } = getHordeStyling();

    const jobHistorySpan = useMemo(() => ({
        start: buildHealthState.startDate,
        end: buildHealthState.endDate
    }), 
    // eslint-disable-next-line react-hooks/exhaustive-deps -- All necessary dependencies included for MobX observables
    [buildHealthState.startDate, buildHealthState.endDate]);

    const filter = useMemo(() => ({
        streams: buildHealthState.stepOutcomeEnabledStreamKeys,
        jobs: buildHealthState.stepOutcomeEnabledJobKeys,
        steps: buildHealthState.stepOutcomeEnabledStepKeys,
        jobHistorySpan,
        includePreflights: buildHealthState.includePreflight,
    }), 
    // eslint-disable-next-line react-hooks/exhaustive-deps -- All necessary dependencies included for MobX observables
    [
        buildHealthState.stepOutcomeEnabledStreamKeys,
        buildHealthState.stepOutcomeEnabledJobKeys,
        buildHealthState.stepOutcomeEnabledStepKeys,
        jobHistorySpan,
        buildHealthState.includePreflight
    ]);

    const uiOptions = useMemo(() => ({
        includeDateAnchors: buildHealthUIState.includeDateAnchors,
        skippedAsRed: buildHealthUIState.skippedIsFailure,
        warningsAsSummarySuccess: buildHealthUIState.warningsAsSummarySuccess
    }), 
    // eslint-disable-next-line react-hooks/exhaustive-deps -- All necessary dependencies included for MobX observables
    [
        buildHealthUIState.includeDateAnchors,
        buildHealthUIState.skippedIsFailure,
        buildHealthUIState.warningsAsSummarySuccess
    ]);

    return (
        <Stack className={hordeClasses.horde}>
            <BuildHealthUrlSync buildHealthController={buildHealthController} />
            <TopNav />
            <Breadcrumbs items={[{ text: 'Build Health' }]} />
            <Stack horizontal>
                <div key={`windowsize_automationview_${windowSize.width}_${windowSize.height}`} style={{ width: 0, flexShrink: 0, backgroundColor: modeColors.background }} />
                <Stack horizontalAlign="center" grow styles={{ root: { width: "100%", padding: 12, backgroundColor: modeColors.background } }}>
                    <Stack styles={{ root: { width: "100%" } }}>
                        <Stack horizontal styles={{ root: { minHeight: '85vh' } }} >
                            <BuildHealthSidebar handler={handler} buildHealthOptions={buildHealthController} />
                            <Stack id="parent-buildhealth-stepoutcome" className={stepOutcomeTableClasses.root} grow style={{ overflowX: "auto", overflowY: "visible", minWidth: "800px", position: "relative", border: `${modeColors.content} solid 2px` }}>
                                <StepOutcomeView key="step-outcome-inline" filter={filter} uiOptions={uiOptions} />
                            </Stack>
                        </Stack>
                    </Stack>
                </Stack>
            </Stack>
        </Stack>
    );
});

// #endregion -- Primary View Components --

// #region -- Script --

const buildHealthState = new BuildHealthOptionsState();
const buildHealthUIState = new BuildHealthUIOptionsState();
const buildHealthController = new BuildHealthOptionsController(buildHealthState, buildHealthUIState);
const handler = new BuildHealthDataHandler(buildHealthState, buildHealthController);

// #endregion -- Script --