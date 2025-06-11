import { mergeStyles, mergeStyleSets, Text, ComboBox, IComboBoxOption, SelectableOptionMenuItemType, IContextualMenuProps, IContextualMenuItem, IconButton, IContextualMenuListProps, Stack, Checkbox, FontIcon } from "@fluentui/react";
import { MetadataRef, PhaseSessionResult, TestDataHandler, TestNameRef, TestPhaseStatus, TestSessionDetails, TestSessionResult } from "./testData";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { useEffect, useState } from "react";
import { TestOutcome, TestPhaseOutcome } from "./api";
import { PhaseHistoryGraph } from "./phaseHistoryGraph";
import { projectStore } from "horde/backend/ProjectStore";

export type PhaseSessionCallback = (session: PhaseSessionResult) => void;

export const styles = {
    labelSmall: {
        fontSize: 12,
        fontWeight: "bold"
    },
    textSmall: {
        fontSize: 12
    },
    textLarge: {
        fontSize: 24
    },
    defaultButton: {
        backgroundColor: "#035ca1"
    },
    defaultFilter: {
        backgroundColor: "#0078d4"
    },
    defaultCheckbox: {
        root: {
            height: 15
        },
        text: {
            fontSize: 11,
            marginLeft: 0,
            lineHeight: 15
        },
        checkbox: {
            height: 15,
            width: 15
        }
    },
    icon: {
        cursor: "default",
        height: 15,
        paddingTop: 1
    },
}

const barStyles = mergeStyleSets({

    stripes: {
        backgroundImage: 'repeating-linear-gradient(-45deg, rgba(255, 255, 255, .2) 25%, transparent 25%, transparent 50%, rgba(255, 255, 255, .2) 50%, rgba(255, 255, 255, .2) 75%, transparent 75%, transparent)',
    }

});

export const MultiOptionChooser: React.FC<{options: IComboBoxOption[], initialSelection: string[], updateKeys: (selectedKeys: string[]) => void, placeholder?: string, style?: any, disabled?: boolean }> = ({ options, initialSelection, updateKeys, placeholder, style, disabled }) => {
    const [selection, setSelection] = useState<string[]>(initialSelection);
    const optionsWithSelectAll = [...options];

    useEffect(() => {
        // keep input selection in sync
        if (selection.toString() !== initialSelection.toString()) {
            setSelection(initialSelection);
        }
    }, [initialSelection]);

    if (selection.length === options.length) {
        selection.push('selectAll');
    }

    optionsWithSelectAll.unshift({ key: 'selectAll', text: 'Select All', itemType: SelectableOptionMenuItemType.SelectAll });

    return <ComboBox styles={{ root: style }} placeholder={placeholder ?? "None"} selectedKey={selection} multiSelect options={optionsWithSelectAll} disabled={disabled}
        onChange={(_, option) => {
            if (option) {
                if (option.itemType === SelectableOptionMenuItemType.SelectAll) {
                    setSelection(option.selected? optionsWithSelectAll.map((o) => o.key as string) : []);
                    return;
                }
                const key = option.key as string;
                const index = selection.indexOf(key);
                if (index === -1 && option.selected) {
                    selection.push(key);
                } else if (index >= 0 && !option.selected) {
                    selection.splice(index, 1);
                }
                setSelection([...selection]);
            }
        }}
        onMenuDismissed={() => {
            updateKeys(selection.filter((k) => k !== 'selectAll'));
        }} />
};

export type StatusBarStack = {
    value: number,
    title?: string,
    titleValue?: string,
    color?: string,
    onClick?: () => void,
    stripes?: boolean,
}

export const StatusBar = (stack: StatusBarStack[], width: number, height: number, basecolor?: string, style?: any): JSX.Element => {

    stack = stack.filter(s => s.value > 0);

    const mainTitle = stack.map((item) => {
        return !item.titleValue ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ backgroundColor: basecolor, width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            {stack.map((item) => <span key={item.title!}
                onClick={item.onClick}
                className={item.stripes ? barStyles.stripes : undefined}
                style={{
                width: `${item.value}%`, height: '100%',
                backgroundColor: item.color,
                display: 'block',
                cursor: item.onClick ? 'pointer' : 'inherit',
                backgroundSize: `${height * 2}px ${height * 2}px`
                }} />)}
        </div>
    );
}

export const SessionStatusBar = (session: TestSessionResult | TestSessionDetails, width: number, height: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phasesSucceededCount + session.phasesFailedCount + session.phasesUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 50) / 50;
    const metaUnspecifiedFactor = Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 50) / 50;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && metaFailedFactor < 1 && metaUnspecifiedFactor < 1;
    if (!bDisplayBar) return undefined

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: "Unspecified",
            titleValue: `${ Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Unspecified)!,
            stripes: true
        },
        {
            value: metaFailedFactor * 100,
            title: "Failure",
            titleValue: `${ Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 100)}%`,
            color: statusColors.get(StatusColor.Failure)!,
            stripes: true
        }
    ];

    return StatusBar(stack, width, height, statusColors.get(StatusColor.Success)!, { margin: '3px !important' });
}

export const StatusPie = (stack: StatusBarStack[], radius: number, style?: any): JSX.Element => {

    const width = radius * 2;
    const height = width;

    stack = stack.filter(s => s.value > 0);
    let offset = 0;
    const stackOffsets = stack.map(s => {
        const stepOffset = offset;
        offset += s.value;
        return stepOffset;
    });

    const mainTitle = stack.map((item) => {
        return item.titleValue === undefined ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
    }).join(' ');

    return (
        <div className={mergeStyles({ width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
            <svg width={width} height={height} viewBox={`0 0 64 64`}>
                {stack.map((item, index) => <circle key={item.title!} r="25%" cx="50%" cy="50%" strokeWidth="50%" transform={`rotate(-90) translate(-64)`} fill="transparent"
                                        stroke={item.color}
                                        strokeDashoffset={`-${stackOffsets[index]}`}
                                        strokeDasharray={`${item.value} 100`}
                                        onClick={item.onClick} />)
                }
            </svg>
        </div>
    );
}

export const SessionStatusPie = (session: TestSessionResult, radius: number): JSX.Element | undefined => {
    const sessionTotalCount = session.phasesSucceededCount + session.phasesFailedCount + session.phasesUnspecifiedCount;
    const metaFailedFactor = Math.ceil(session.phasesFailedCount / (sessionTotalCount || 1) * 100) / 100;
    const metaUnspecifiedFactor = Math.ceil(session.phasesUnspecifiedCount / (sessionTotalCount || 1) * 100) / 100;

    const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && (metaFailedFactor + metaUnspecifiedFactor) < 1;
    if (!bDisplayBar) return;

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: metaUnspecifiedFactor * 100,
            title: "Unspecified",
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: metaFailedFactor * 100,
            title: "Failure",
            color: statusColors.get(StatusColor.Failure)!
        },
        {
            value: (1 - (metaFailedFactor + metaUnspecifiedFactor)) * 100,
            title: "Passed",
            color: statusColors.get(StatusColor.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

export const PhasesStatusPie = (phases: TestPhaseStatus[], radius: number): JSX.Element | undefined => {
    const totalCount = phases.length || 1;
    let phasesFailedCount = 0;
    let phasesUnspecifiedCount = 0;
    let phasesSkippedCount = 0
    phases.forEach(p => {
        switch (p.outcome) {
            case TestPhaseOutcome.Skipped:
                ++phasesSkippedCount;
                break;
            case TestPhaseOutcome.Failed:
            case TestPhaseOutcome.Interrupted:
                ++phasesFailedCount;
                break;
            case TestPhaseOutcome.Unknown:
            case TestPhaseOutcome.NotRun:
                ++phasesUnspecifiedCount;
                break;
        }
    });

    const failedFactor = Math.ceil(phasesFailedCount / totalCount * 100) / 100;
    const unspecifiedFactor = Math.ceil(phasesUnspecifiedCount / totalCount * 100) / 100;
    const skippedFactor = Math.ceil(phasesSkippedCount / totalCount * 100) / 100;

    const statusColors = dashboard.getStatusColors();

    const stack: StatusBarStack[] = [
        {
            value: unspecifiedFactor * 100,
            title: "Unspecified",
            color: statusColors.get(StatusColor.Unspecified)!
        },
        {
            value: skippedFactor * 100,
            title: "Skipped",
            color: statusColors.get(StatusColor.Skipped)!
        },
        {
            value: failedFactor * 100,
            title: "Failure",
            color: statusColors.get(StatusColor.Failure)!
        },
        {
            value: (1 - (failedFactor + unspecifiedFactor + skippedFactor)) * 100,
            title: "Passed",
            color: statusColors.get(StatusColor.Success)!
        }
    ];

    return StatusPie(stack, radius);
}

export const SessionValues = (session: TestSessionResult, style?: any): JSX.Element => {
    const statusColors = dashboard.getStatusColors();
    return <Text style={style}>
                {!!session.phasesUnspecifiedCount && <span style={{color: statusColors.get(StatusColor.Unspecified)}}> Unspecified: {session.phasesUnspecifiedCount}</span>}
                {!!session.phasesFailedCount && <span style={{color: statusColors.get(StatusColor.Failure)}}> Failed: {session.phasesFailedCount}</span>}
                {!!session.phasesSucceededCount && <span style={{color: statusColors.get(StatusColor.Success)}}> Success: {session.phasesSucceededCount}</span>}
            </Text>
}

export const getPhaseSessionStatusColor = (phase: PhaseSessionResult | TestPhaseStatus) => {
    const statusColors = dashboard.getStatusColors();
    let color = statusColors.get(StatusColor.Unspecified)!
    switch(phase.outcome) {
        case TestPhaseOutcome.Skipped:
            color = statusColors.get(StatusColor.Skipped)!
            break;
        case TestPhaseOutcome.Failed:
            color = statusColors.get(StatusColor.Failure)!
            break;
        case TestPhaseOutcome.Success:
            color = statusColors.get(phase.hasWarning? StatusColor.Warnings : StatusColor.Success)!
            break;
    }

    return color;
}

export const getTestSessionStatusColor = (test: TestSessionResult | TestSessionDetails) => {
    const statusColors = dashboard.getStatusColors();
    let color = statusColors.get(StatusColor.Success);
    if (test.outcome === TestOutcome.Failure) {
        color = statusColors.get(StatusColor.Failure);
    } else if (test.outcome === TestOutcome.Unspecified) {
        color = statusColors.get(StatusColor.Unspecified);
    }

    return color;
}

export const PhaseHistoryGraphWidget: React.FC<{test: TestNameRef, phaseKey: string, meta: MetadataRef, streamId: string, sessionId?: string, handler: TestDataHandler, onClick: PhaseSessionCallback, withoutHeader?: boolean}> = ({ test, phaseKey, meta, streamId, sessionId, handler, onClick, withoutHeader }) => {
    const [container, setContainer] = useState<HTMLDivElement | null>(null);
    const [state, setState] = useState<{ graph?: PhaseHistoryGraph }>({});

    useEffect(() => {
        const graph = new PhaseHistoryGraph(test, phaseKey, streamId, handler, onClick);
        setState({ graph: graph });
    }, [test, phaseKey, streamId, onClick]);

    useEffect(() => {
        // refresh on meta or sessionId update
        try {
            container && state.graph?.render(container, meta, sessionId, withoutHeader);
        } catch (err) {
            console.error(err);
        }
    }, [container, state, meta, sessionId])

    if (!state.graph) {
        return null;
    }

    const graph_container_id = `test_history_graph_container_${test!.id}_${meta.id}_${phaseKey}_${streamId}`;

    return <div id={graph_container_id} style={{ userSelect: "none", position: "relative" }} ref={(ref: HTMLDivElement) => setContainer(ref)}/>
}

export const getStreamOptions = (streams: string[], onClick: (stream: string) => void, selected?: string): IContextualMenuProps => {
    const projectItems: Map<string, Map<string, IContextualMenuItem[]>> = new Map();

    projectStore.projects.sort(
        (a, b) => a.order - b.order
    ).forEach(p => {
        p.categories?.forEach(category => {
            category.streams.forEach(a => {
                if (!category.showOnNavMenu || !streams.includes(a)) return;

                const projectName = p.name ?? 'Unknown';
                if (!projectItems.has(projectName)) {
                    projectItems.set(projectName, new Map());
                }

                const categoryItems = projectItems.get(projectName)!;
                if (!categoryItems.has(category.name)) {
                    categoryItems.set(category.name, []);
                }

                categoryItems.get(category.name)?.push({
                    key: `streams_${projectStore.streamById(a)?.fullname}`,
                    text: projectStore.streamById(a)?.name ?? a,
                    onClick: () => onClick(a),
                    disabled: a === selected
                });
            });
        });
    });

    const options: IContextualMenuItem[] = projectItems.entries().map(
        ([name, categories]) => {
            // if more than one catergory and more than 8 streams overall, do a full break down of the catergories
            const hasCategoriesAndManyItems = categories.size > 1 && categories.values().map(c => c.length).reduce((acc, l) => acc + l, 0) > 8;
            return {
                key: `project_${name}`,
                text: name,
                subMenuProps: {
                    shouldFocusOnMount: true,
                    subMenuHoverDelay: 0,
                    items: (
                        hasCategoriesAndManyItems ?
                            categories.entries().map(
                                ([cat, items]) => {
                                    return {
                                        key: `category_${cat}`,
                                        text: cat,
                                        subMenuProps: {
                                            shouldFocusOnMount: true,
                                            subMenuHoverDelay: 0,
                                            items: items
                                        }
                                    }
                            }).toArray()
                            : categories.values().toArray().flat())
                }
            }
    }).toArray();

    return {
            shouldFocusOnMount: true,
            subMenuHoverDelay: 0,
            items: options,
        };
}

export type ICheckListOption = IContextualMenuItem & {
    checked: boolean,
    color?: string,
}

export const getPhaseOutcomeOptions = (): ICheckListOption[] => {
    const statusColors = dashboard.getStatusColors();
    return [
        {
            key: TestOutcome.Unspecified,
            text: 'Unspecified',
            checked: true,
            color: statusColors.get(StatusColor.Unspecified)
        },
        {
            key: TestOutcome.Skipped,
            text: 'Skipped',
            checked: true,
            color: statusColors.get(StatusColor.Skipped)
        },
        {
            key: TestOutcome.Failure,
            text: 'Failed',
            checked: true,
            color: statusColors.get(StatusColor.Failure)
        },
        {
            key: TestOutcome.Success,
            text: 'Passed',
            checked: true,
            color: statusColors.get(StatusColor.Success)
        },
    ]
}

class PhaseFiltersContext {
    constructor() {
        this._outcomeOptions = getPhaseOutcomeOptions();
        this._names = new Map();
    }

    get OutcomeOptions() {
        return this._outcomeOptions
    }

    filterTestPhases(testId: string, phases: TestPhaseStatus[]) {
        const outcomes = this.getFilteredOutcomes();
        const names = this.getFilteredNames(testId);
        return phases.filter(phase => phase.isMatch(names, outcomes));
    }

    getFilteredOutcomes() {
        const outcome: Set<TestPhaseOutcome> = new Set();
        this._outcomeOptions.filter(option => option.checked).forEach(option => {
            switch(option.key) {
                case TestOutcome.Unspecified:
                    outcome.add(TestPhaseOutcome.NotRun);
                    outcome.add(TestPhaseOutcome.Unknown);
                    break;
                case TestOutcome.Skipped:
                    outcome.add(TestPhaseOutcome.Skipped);
                    break;
                case TestOutcome.Failure:
                    outcome.add(TestPhaseOutcome.Failed);
                    outcome.add(TestPhaseOutcome.Interrupted);
                    break;
                case TestOutcome.Success:
                    outcome.add(TestPhaseOutcome.Success);
                    break;
            }
        });
        return outcome;
    }

    getFilteredNames(testId: string) {
        return this._names.get(testId) ?? [];
    }

    setFilteredNames(testId: string, names: string[]) {
        this._names.set(testId, names.map(n => n.toLowerCase()));
    }

    private _outcomeOptions: ICheckListOption[];
    private _names: Map<string, string[]>;
}
export const phaseFiltersContext = new PhaseFiltersContext();

export const CheckListOption: React.FC<{options: ICheckListOption[], onChange: (items: ICheckListOption[]) => void}> = ({options, onChange}) => {
    const [items, setItems] = useState<ICheckListOption[]>([]);
    const [update, setUpdate] = useState<number>(0);

    useEffect(() => {
        const initItems: ICheckListOption[] = [{
            key: 'SelectAll',
            text: 'Select All',
            checked: !options.some(i => !i.checked)
        }];
        
        initItems.push(...options);

        setItems(initItems);
        setUpdate(1);
    }, [options]);

    if (!items.length && !update) return;

    const fitlerOptions: IContextualMenuProps = {
        items: items,
        onRenderMenuList: (props: IContextualMenuListProps) =>
                <Stack tokens={{childrenGap: 6}} style={{margin: '3px 2px'}}>
                    {props.items.map(item => <Checkbox
                                                key={item.key}
                                                label={item.text}
                                                checked={item.checked}
                                                indeterminate={item.key === 'SelectAll' && !item.checked && props.items.slice(1).some(i => i.checked)}
                                                onChange={
                                                    (ev, checked) => {
                                                        item.checked = checked;
                                                        if (item.key === 'SelectAll') {
                                                            props.items.forEach(i => i.checked = checked);
                                                        } else {
                                                            props.items[0].checked = !props.items.slice(1).some(i => !i.checked);
                                                        }
                                                        setUpdate(update + 1);
                                                        onChange(items.slice(1));
                                                    }
                                                }
                                                onRenderLabel={(props) => {
                                                    return <Stack horizontal verticalAlign="center">
                                                                <Stack style={{ paddingRight: 5 }}>
                                                                    <FontIcon style={{ fontSize: 12, color: item.color }} iconName={!!item.color? "Square" : "MultiSelect"} />
                                                                </Stack>
                                                                <Text>{props?.label}</Text>
                                                            </Stack>
                                                }}
                                            />)}
                </Stack>
    }

    return  <IconButton
                iconProps={{iconName: "PageListFilter"}}
                menuProps={fitlerOptions}
                style={{
                    fontSize:16, height: 28,
                    border: '1px solid', borderColor: dashboard.darktheme ? "#4D4C4B" : "#6D6C6B", borderRadius: 4,
                    backgroundColor: dashboard.darktheme ? "rgba(255, 255, 255, 0.1)" : "rgba(0, 0, 0, 0.3)",
                    color: 'white'
                }}
            />
}
