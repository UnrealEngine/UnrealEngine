import { IconButton, Stack, Text, Spinner, SpinnerSize, Link, FontIcon, IPlainCardProps, DirectionalHint, HoverCard, HoverCardType, mergeStyleSets, mergeStyles, DefaultButton, TooltipHost, Icon, ITag, TagPicker, IPickerItemProps, Label, List, Image, Checkbox } from "@fluentui/react";
import { useState, useEffect, useCallback, useRef, memo, useMemo } from "react";
import { observer } from "mobx-react-lite";
import { TestDataHandler, TestSessionDetails, TestPhaseStatus, DeviceRef, MetadataRef } from "./testData";
import { EventEntry, EventLevel, ImageCompare, LogPropertyType, TestPhaseOutcome } from './api';
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { ChangeButton, JobParameters } from "horde/components/ChangeButton";
import { getShortNiceTime, msecToElapsed } from "horde/base/utilities/timeUtils";
import { getHordeTheme } from "horde/styles/theme";
import { DashboardPreference } from "horde/backend/Api";
import { isBright } from "horde/base/utilities/colors";
import { PhasesStatusPie } from "./testAutomationCommon";
import { projectStore } from "horde/backend/ProjectStore";

const styles = {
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

let eventStyles: any = undefined;
const getEventStyling = () => {
    if (eventStyles) return eventStyles;

    const colors = dashboard.getStatusColors();
    const errorColorPref = dashboard.getPreference(DashboardPreference.ColorError);
    const errorHighlight = errorColorPref ? isBright(errorColorPref) ? "brightness(0.9)" : "brightness(1.2)" : "";

    const eventClass = mergeStyles({
        fontSize: "12px",
        fontFamily: "Horde Cousine Regular",
        paddingBottom: 3,
        paddingTop: 3,
        paddingRight: 5,
        paddingLeft: 3
    });

    eventStyles = mergeStyleSets({
        event: eventClass,
        eventWarning: [{
            background: dashboard.darktheme ? "#1E1817" : "#FEF8E7",
            borderLeftStyle: 'solid',
            borderLeftColor: colors.get(StatusColor.Warnings)!
        }, eventClass],
        eventError: [{
            background: dashboard.darktheme ? "#330606" : "#FEF6F6",
            borderLeftStyle: 'solid',
            borderLeftColor: colors.get(StatusColor.Failure)!
        }, eventClass],
        failureButton: {
            backgroundColor: errorColorPref ? errorColorPref : dashboard.darktheme ? "#9D1410" : "#EC4C47",
            borderStyle: "hidden",
            color: "#FFFFFF",
            selectors: {
                ':active,:hover': {
                    color: "#FFFFFF",
                    backgroundColor: errorColorPref ? errorColorPref : "#DC3C37",
                    filter: errorHighlight
                }
            }
        },
        failureButtonDisabled: {         
            borderStyle: "hidden",
            color: dashboard.darktheme ? "#909398" : "#616E85 !important",
            backgroundColor: dashboard.darktheme ? "#1F2223" : "#f3f2f1"
        },
    });

    return eventStyles;
}

const missingImage = "/images/missing-image.png";
const MissingImageLabel = (): JSX.Element => { return <span style={{ fontWeight: 'bold' }}> [missing image]</span> }
type ImageData = { link?: string, ref?: string }
type ImageLinks = {
    unapproved: ImageData;
    approved?: ImageData;
    difference?: ImageData;
}

const EventPane: React.FC<{ entry: EventEntry, phase: TestPhaseStatus }> = memo(({entry, phase}) => {
    const [imageInfo, setImageInfo] = useState<ImageLinks | undefined>(undefined);
    const eventStyles = getEventStyling();

    const is_error = entry.level === EventLevel.Error || entry.level === EventLevel.Critical;
    const is_warning = entry.level === EventLevel.Warning;
    const style = is_error ? eventStyles.eventError : (is_warning ? eventStyles.eventWarning : eventStyles.event);

    const need_image_comparison = entry.properties && entry.properties["$type"] === LogPropertyType.ImageCompare;

    useEffect(() => {
        if(need_image_comparison && entry.properties) {
            const imageCompare = entry.properties as ImageCompare;
            const getLinks = async () => {
                if (!phase.artifacts) return;
                let url = await phase.artifacts.getLink(imageCompare.unapproved);
                const imageInfo: ImageLinks = {unapproved: { link: url, ref: imageCompare.unapproved }};
                if (imageCompare.approved) {
                    url = await phase.artifacts.getLink(imageCompare.approved);
                    imageInfo.approved = { link: url, ref: imageCompare.approved };
                }
                if (imageCompare.difference) {
                    url = await phase.artifacts.getLink(imageCompare.difference);
                    imageInfo.difference = { link: url, ref: imageCompare.difference };
                }
                setImageInfo(imageInfo);
            }
            getLinks();
        }
    }, [])

    return <Stack className={style} grow>
                <pre style={{ margin: 0, whiteSpace: "pre-wrap" }}>[{entry.time}] {entry.level}: {entry.message}</pre>
                {need_image_comparison && imageInfo &&
                    <Stack styles={{ root: { paddingLeft: 16, width: '100%' } }}>
                    <Stack><Text variant="medium"><span style={{ fontWeight: "bold" }}>Image comparison: </span>{entry['$text']}</Text></Stack>
                    <Stack horizontal>
                        {imageInfo.approved &&
                            <Stack styles={{ root: { padding: 5 } }}>
                                <a href={imageInfo.approved.link}>
                                    <Image width="100%" style={{ minWidth: 200, maxWidth: 400, minHeight: 120 }} src={imageInfo.approved.link || missingImage} alt={imageInfo.approved.ref} />
                                </a>
                                <Stack.Item align="center">Reference{!imageInfo.approved && MissingImageLabel()}</Stack.Item>
                            </Stack>
                        }
                        {imageInfo.difference &&
                            <Stack styles={{ root: { padding: 5 } }}>
                                <a href={imageInfo.difference.link}>
                                    <Image width="100%" style={{ minWidth: 200, maxWidth: 400, minHeight: 120 }} src={imageInfo.difference.link || missingImage} alt={imageInfo.difference.ref} />
                                </a>
                                <Stack.Item align="center">Difference{!imageInfo.difference && MissingImageLabel()}</Stack.Item>
                            </Stack>
                        }
                        <Stack styles={{ root: { padding: 5 } }}>
                            <a href={imageInfo.unapproved.link}>
                                <Image width="100%" style={{ minWidth: 200, maxWidth: 400, minHeight: 120 }} src={imageInfo.unapproved.link || missingImage} alt={imageInfo.unapproved.ref} />
                            </a>
                            <Stack.Item align="center">Produced{!imageInfo.unapproved && MissingImageLabel()}</Stack.Item>
                        </Stack>
                    </Stack>
                    </Stack>
                }
            </Stack>
});

const OnDeviceCard = (device: DeviceRef): JSX.Element => {
    const meta = device.metadata;
    return <Stack style={{padding: 6}}>
            { meta && <Stack horizontal tokens={{childrenGap: 4}}>
                        <Stack tokens={{childrenGap: 4}}>
                            {Object.keys(meta).map((key, i) => <Stack style={{fontWeight: "bold"}} key={`device-${device.name}-key-${i}`}>{key}: </Stack>)}
                        </Stack>
                        <Stack tokens={{childrenGap: 4}}>
                            {Object.values(meta).map((value, i) => <Stack key={`device-${device.name}-value-${i}`}>{value}</Stack>)}
                        </Stack>
                </Stack>
            }
            { !meta && <Text>no metadata</Text> }
        </Stack>;
}

const DeviceItem = (device: DeviceRef): JSX.Element => {
    const deviceCardProps: IPlainCardProps = {
        renderData: device,
        onRenderPlainCard: OnDeviceCard,
        directionalHint: DirectionalHint.topRightEdge,
        gapSpace: 8,
        calloutProps: { isBeakVisible: true }
    };

    return <HoverCard plainCardProps={deviceCardProps} type={HoverCardType.plain} cardOpenDelay={20} key={device.name}>
                <Text style={{fontSize: 12, cursor: 'pointer' }}>{device.name}</Text>
            </HoverCard>
}

const TestPhaseExpandPane: React.FC<{ phase: TestPhaseStatus, onEventsLoaded?: () => void, handler: TestDataHandler }> = memo(({ phase, onEventsLoaded, handler }) => {
    const [events, setEvents] = useState<EventEntry[] | undefined>(undefined);
    const [filterError, setFilterError] = useState<boolean | undefined>(true);
    const [filterWarning, setFilterWarning] = useState<boolean | undefined>(true);
    const [filterInfo, setFilterInfo] = useState<boolean | undefined>(phase.outcome !== TestPhaseOutcome.Failed);

    useEffect(() => {
        handler.queryPhase(phase, handler.stream!).then(() => {
            phase.fetchEventStream().then((value) => {
                setEvents(value ?? []);
            }).catch((reason) => setEvents([{level: EventLevel.Error, message: `Could not retrieve test events: ${reason}`, format: "", time: "", id: 0}]));
        });
    }, []);

    useEffect(() => {
        if (events) onEventsLoaded?.();
    }, [events]);

    const isEntryNeedDisplay = useCallback((event: EventEntry): boolean => {
        const eventType = event.level;
        if (filterError && eventType === EventLevel.Error) {
            return true;
        }
        if (filterWarning && eventType === EventLevel.Warning) {
            return true;
        }
        if (filterInfo && eventType === EventLevel.Information) {
            return true;
        }

        return false;
    }, [filterError, filterWarning, filterInfo]);

    const borderColor = dashboard.darktheme ? "#4D4C4B" : "#6D6C6B";

    return <Stack>
                {!events &&
                    <Stack horizontalAlign='center' style={{ padding: 12}} tokens={{ childrenGap: 10 }}>
                        <Text style={styles.textSmall}>Loading Data</Text>
                        <Spinner size={SpinnerSize.medium} />
                    </Stack>
                }

                {!!events &&
                    <Stack style={{margin: 3}} tokens={{childrenGap: 3}}>
                        <Stack>[ History graph place holder ]</Stack>
                        <Stack style={{borderWidth: 1, borderColor: borderColor, borderStyle: 'solid', padding: 6}} tokens={{childrenGap: 3}}>
                            <Stack horizontal tokens={{childrenGap: 8}}>
                                <Text><span style={styles.labelSmall}>Run on: </span><span>{getShortNiceTime(phase.start, true, true, true)}</span></Text>
                                <Text><span style={styles.labelSmall}> For: </span><span>{msecToElapsed(phase.duration * 1000, true, true)}</span></Text>
                                {!!phase.devices.length &&
                                    <Stack horizontal tokens={{childrenGap: 4}} verticalAlign="end">
                                        <Text style={styles.labelSmall}> Devices: </Text>
                                        {phase.devices.map(d => DeviceItem(d))}
                                    </Stack>
                                }
                                <Stack verticalAlign="center" horizontal tokens={{ childrenGap: 5 }} style={{borderWidth: '0px 1px', paddingLeft: 9, paddingRight: 9, borderStyle: 'solid', borderColor: borderColor}}>
                                    <FontIcon iconName="PageListFilter" title="Events filtering" style={styles.icon} />
                                    <Checkbox styles={styles.defaultCheckbox} label="Error" defaultChecked={filterError} onChange={(_: any, checked?: boolean) => setFilterError(checked)} disabled={!events.length}/>
                                    <Checkbox styles={styles.defaultCheckbox} label="Warning" defaultChecked={filterWarning} onChange={(_: any, checked?: boolean) => setFilterWarning(checked)} disabled={!events.length}/>
                                    <Checkbox styles={styles.defaultCheckbox} label="Info" defaultChecked={filterInfo} onChange={(_: any, checked?: boolean) => setFilterInfo(checked)} disabled={!events.length}/>
                                </Stack>
                                <Stack horizontalAlign="end">
                                    <DefaultButton style={{ fontSize: 11, padding: 0, height: 18, backgroundColor: styles.defaultButton.backgroundColor }}
                                        onClick={(ev) => {
                                            ev.stopPropagation();
                                            /** do something */
                                        }}>Artifacts</DefaultButton>
                                </Stack>
                            </Stack>
                            <Stack style={{ paddingTop: 6, paddingBottom: 6}}>
                                { events.map((e, i) => isEntryNeedDisplay(e) && <EventPane key={`phase-${phase.key}-event-${i}`} entry={e} phase={phase}/>)}
                                { !events.length && <Text style={styles.textSmall}>No events</Text>}
                            </Stack>
                        </Stack>
                    </Stack>
                }
            </Stack>
});

const TestPhaseSection: React.FC<{ phase: TestPhaseStatus, focused: boolean, handler: TestDataHandler }> = memo(({ phase, focused, handler }) => {
    const [expanded, setExpanded] = useState(false);

    useEffect(() => {
        if (focused && !expanded) {
            setExpanded(true);
        }
        scrollToSelected();
    }, [focused]);

    const registerRef = useCallback((ref: any) => {
        phase.componentRef = ref;
    }, []);

    const scrollToSelected = useCallback(() => {
        if (expanded && focused) {
            const component = phase.componentRef;
            if (!component) return;
            component.scrollIntoView();
       }
    }, [focused, expanded]);

    const toggleView = useCallback(() => {
        if (!expanded) {
            handler.setSearchParam("phase", phase.key);
        } else if(focused) {
            handler.removeSearchParam('phase');
        }
        setExpanded(!expanded);
    }, [focused, expanded]);
    
    const borderColor = dashboard.darktheme ? "#4D4C4B" : "#6D6C6B";
    const statusColors = dashboard.getStatusColors();
    let color = statusColors.get(StatusColor.Unspecified);
    switch(phase.outcome) {
        case TestPhaseOutcome.Failed:
            color = statusColors.get(StatusColor.Failure);
            break;
        case TestPhaseOutcome.Success:
            color = statusColors.get(phase.hasWarning? StatusColor.Warnings : StatusColor.Success);
            break;
    }

    return <Stack style={{ borderTopWidth: 1, borderTopColor: borderColor, borderTopStyle: 'solid', paddingTop: 3, paddingBottom: 6 }}>
                <div ref={registerRef}>
                    <Stack tokens={{childrenGap: 2}}>
                        <Stack horizontal verticalAlign="center">
                            <Stack style={{ paddingTop: 1, paddingRight: 4, cursor: "pointer" }} onClick={toggleView}>
                                <FontIcon style={{ fontSize: 13 }} iconName={expanded ? "ChevronDown" : "ChevronRight"} />
                            </Stack>
                            <Text style={{fontSize: 13, fontWeight: 600}}>{phase.name}</Text>
                        </Stack>
                        <Stack horizontal verticalAlign="center">
                            <Stack style={{ paddingLeft: 5, paddingRight: 4 }}>
                                <FontIcon style={{ fontSize: 12, color: color }} iconName="Square" />
                            </Stack>
                            <Text style={{fontSize: 11}}>{phase.outcome}</Text>
                        </Stack>
                    </Stack>
                </div>
                {expanded && <TestPhaseExpandPane phase={phase} onEventsLoaded={scrollToSelected} handler={handler}/>}
            </Stack>
});


const onRenderSuggestionsItem = (item: ITag) => {
    return <Stack style={{height: 24, padding: 4}}>
                <Text title={item.name} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 300, fontSize: 12}}>{item.name}</Text>
            </Stack>
}

const onRenderItem = (props: IPickerItemProps<ITag>) => {
    const item = props.item;
    return <Stack key={`picker_item_${item.name}`} horizontal verticalAlign="center" verticalFill={true} style={{ marginRight: 2 }}>
                <TooltipHost content={item.name} delay={0} closeDelay={500}>
                    <FontIcon
                        style={{ fontSize: 13, padding: 4, paddingTop: 5, cursor: 'pointer', backgroundColor: styles.defaultFilter.backgroundColor, borderRadius: 3}}
                        iconName="Filter"
                        title="Remove"
                        onClick={props.onRemoveItem} />
                </TooltipHost>
            </Stack>
}

const getTextFromTag = (item: ITag) => item.name;

const PhaseFilter: React.FC<{phases: TestPhaseStatus[], onChange: (items: string[]) => void, onFocus?: () => void, onBlur?: () => void}> = ({ phases, onChange, onFocus, onBlur }) => {
    const [filters, setFilters] = useState<ITag[]>([]);
    const phaseTags = useRef<ITag[]>();

    useEffect(() => {
        const tokens: ITag[] = (new Set(phases.map(p => (p.name.split('.'))).flat())).keys().map(token => ({key: token.toLowerCase(), name: token})).toArray().sort((a, b) => a.key.length - b.key.length);
        const tags: ITag[] = phases.map(p => ({key: `@${p.name.toLowerCase()}`, name: `@${p.name}`}));
        phaseTags.current = [...tokens, ...tags];
    }, [phases]);
    
    const filterSelectedTests = useCallback((filterText: string): ITag[] => {
        if (filterText.length < 2) return [];
        const lowerText = filterText.toLowerCase();
        const closestTags = phaseTags.current?.values().filter((tag) => (tag.key as string).indexOf(lowerText) >= 0).take(10).toArray() ?? [];
        const isTagExist = closestTags.find((tag) => tag.key === lowerText);
        if (!isTagExist) closestTags.splice(0, 0, {key: lowerText, name: filterText});
        return closestTags;
    }, [phases]);

    return <TagPicker
                styles={{
                    text: { minWidth: 210, maxWidth: 450, maxHeight: 28, display: 'inline-flex', flexWrap: 'nowrap' },
                    input: { height: 28, minWidth: 40, maxWidth: 200 },
                    itemsWrapper: { marginLeft: 3, marginTop: 2, marginRight: 3, marginBottom: 2, height: 28, maxWidth: 400, overflow: 'hidden' }
                }}
                onRenderItem={onRenderItem}
                onRenderSuggestionsItem={onRenderSuggestionsItem}
                removeButtonAriaLabel="Remove"
                selectionAriaLabel="Filter phases"
                selectedItems={filters}
                onResolveSuggestions={filterSelectedTests}
                getTextFromItem={getTextFromTag}
                onChange={(tags) => {
                    let items = tags ?? [];
                    const uniqueTags = new Set(items.map(i => i.key));
                    items = uniqueTags.keys().map(k => items.find(i => i.key === k)!).toArray();
                    setFilters(items);
                    onChange(items.map(t => t.name));
                }}
                inputProps={{ placeholder: "Filter", onFocus: onFocus, onBlur: onBlur }}
            />
}

class CircularList<T> {
    constructor(items: T[]) {
        this._items = items;
        this._cursor = -1;
    }

    setCursor(item: T | undefined): number {
        if (item === undefined) {
            this._cursor = -1;
        } else {
            this._cursor = this._items.findIndex(i => i === item);
        }

        return this._cursor;
    }

    get selected(): T | undefined {
        if (this._cursor === -1) return;
        return this._items[this._cursor];
    }

    next(): T {
        if (++this._cursor === this._items.length) this._cursor = 0;
        return this._items[this._cursor];
    }

    back(): T {
        if (--this._cursor < 0) this._cursor = this._items.length - 1;
        return this._items[this._cursor];
    }

    get cursor() {
        return this._cursor;
    }

    get length() {
        return this._items.length;
    }

    private _cursor: number;
    private _items: T[];
}

export const TestPhasesView: React.FC<{ testDataId: string, handler: TestDataHandler, onDismiss: () => void }> = observer(({ testDataId, handler, onDismiss }) => {
    const [sessionDetails, setSessionDetails] = useState<TestSessionDetails | undefined>(undefined);
    const [filteredPhases, setFilteredPhases] = useState<TestPhaseStatus[]>([]);
    const failureCursor = useRef<CircularList<string>>();
    const listRef = useRef<List>();
    const job = useRef<{params?: JobParameters, rangeCL?: number}>();
    const selectedPhase = handler.getSearchParam('phase') as string | undefined;

    handler.subscribeToTestDataQueryLoading();
    handler.subscribeToSearch();

    const updateFilter = useCallback((phases: TestPhaseStatus[]) => {
        const failures = phases.filter((p) => p.outcome !== TestPhaseOutcome.Success && p.outcome !== TestPhaseOutcome.NotRun && p.outcome !== TestPhaseOutcome.Skipped).map((p) => p.key) ?? [];
        failureCursor.current = new CircularList(failures);
        failureCursor.current.setCursor(selectedPhase);
        setFilteredPhases(phases);
    }, [handler.searchUpdated]);

    const onRenderCell = useCallback(
        (phase: TestPhaseStatus) => <TestPhaseSection key={phase.key} phase={phase} focused={selectedPhase === phase.key} handler={handler}/>
        , [handler.searchUpdated]);

    useEffect(() => {
        handler.queryTestData(testDataId).then((fetchedSessionDetails) => {
            if (fetchedSessionDetails) {
                setSessionDetails(fetchedSessionDetails);
                updateFilter(fetchedSessionDetails.phases);
                job.current = {
                    params: {
                        id: fetchedSessionDetails.jobId,
                        streamId: fetchedSessionDetails.streamId,
                        change: fetchedSessionDetails.commitOrder,
                    },
                    rangeCL: fetchedSessionDetails.session ?
                        handler.getStatusStream(fetchedSessionDetails.streamId)?.getPreviousSession(fetchedSessionDetails.test!, fetchedSessionDetails.meta!, fetchedSessionDetails.session)?.commitOrder
                        : undefined
                }
            }
        });
        setSessionDetails(undefined);
    }, [testDataId]);

    useEffect(() => {
        if (selectedPhase !== failureCursor.current?.selected) {
            failureCursor.current?.setCursor(selectedPhase);
        }
        if (!selectedPhase) return;
        const selectedIndex = filteredPhases.findIndex((phase) => phase.key === selectedPhase);
        if (selectedIndex === -1) return;

        if (!filteredPhases[selectedIndex].componentRef) {
            // force the list to load the page that contains the target item
            listRef.current?.scrollToIndex(selectedIndex);
        }
        // force the list to update in anycase so that the loaded items get the propagation of the search params update
        listRef.current?.forceUpdate();
    }, [handler.searchUpdated, filteredPhases]);

    const StatusPie = useMemo(
        () => <Stack horizontal verticalAlign='center' style={{ height: '100%' }} tokens={{childrenGap: 3}}>
                <Label>{filteredPhases.length} {filteredPhases.length > 1 ? "Phases" : "Phase"}</Label>
                {PhasesStatusPie(filteredPhases, 14)}
            </Stack>, [filteredPhases]);

    const metaString = useMemo(() => sessionDetails?.meta?.getValues().join(' / '), [sessionDetails]);

    const hordeTheme = getHordeTheme();
    const eventStyles = getEventStyling();
    const buttonNoneTextColor = dashboard.darktheme ? "#949898" : "#616e85";
    const errorColorPref = dashboard.getPreference(DashboardPreference.ColorError);
    const failureButtonTextColor = errorColorPref && isBright(errorColorPref) ? "#2d3f5f" : "#F9F9FB";

    const failureEnabled = !!failureCursor.current?.length;
    const failureText = failureEnabled ? failureCursor.current!.length.toString() : "No";

    return <Stack style={{width: '100%', height: '100%'}}>
                {!sessionDetails && handler.testDataQueryLoading &&
                        <Stack horizontalAlign='center' style={{ padding: 12 }} tokens={{ childrenGap: 10 }}>
                            <Text style={styles.textLarge}>Loading Data</Text>
                            <Spinner size={SpinnerSize.large} />
                        </Stack>
                }
                {!sessionDetails && !handler.testDataQueryLoading &&
                    <Stack grow tokens={{childrenGap: 3}} style={{height: '100%'}}>
                        <Stack horizontal verticalAlign="start" tokens={{childrenGap: 10}}>
                            <Stack grow />
                            <Stack style={{ paddingBottom: 4 }}>
                                <IconButton
                                    iconProps={{ iconName: 'Cancel' }}
                                    ariaLabel="Close phase view"
                                    onClick={onDismiss}
                                />
                            </Stack>
                        </Stack>
                        <Stack horizontalAlign='center' style={{ padding: 12 }}>
                            <Text style={styles.textLarge}>No Data</Text>
                        </Stack>
                    </Stack>
                }
                {!!sessionDetails &&
                    <Stack grow tokens={{childrenGap: 3}} style={{height: '100%'}}>
                        <Stack horizontal verticalAlign="start" tokens={{childrenGap: 10}}>
                            <Stack style={{ paddingLeft: 8}} tokens={{childrenGap: 5}}>
                                <Text style={{ fontSize: 16, fontWeight: 600 }}>{`${sessionDetails.name} - ${metaString}`}</Text>
                                <Stack style={{ paddingLeft: 8 }} horizontal tokens={{childrenGap: 8}}>
                                    <Text>{projectStore.streamById(sessionDetails.streamId)?.fullname ?? sessionDetails.streamId}</Text>
                                    <ChangeButton job={job.current?.params} rangeCL={job.current?.rangeCL} />
                                    <Link href={`/job/${sessionDetails.jobId}?step=${sessionDetails.stepId}`} target="_blank"><Text style={{ fontSize: 12, color: hordeTheme.semanticColors.link }}>View Job</Text></Link>
                                    <Text><span style={styles.labelSmall}>Run on: </span><span>{getShortNiceTime(sessionDetails.start, true, true, true)}</span></Text>
                                    <Text><span style={styles.labelSmall}> For: </span><span>{msecToElapsed(sessionDetails.duration * 1000, true, true)}</span></Text>
                                </Stack>
                            </Stack>

                            <Stack grow />

                            {StatusPie}

                            <Stack horizontal verticalAlign='center' style={{ height: '100%' }}>
                                <Stack horizontal verticalAlign='center' style={{position: 'relative'}}>
                                    <TooltipHost content={failureEnabled ? 'Navigate to next failure': ''}>
                                        <DefaultButton
                                            disabled={!failureEnabled} className={failureEnabled ? eventStyles.failureButton : eventStyles.failureButtonDisabled}
                                            style={{ color: failureEnabled ? failureButtonTextColor : buttonNoneTextColor, height: 28, fontSize: 12, paddingLeft: 8, paddingRight: 8, borderRadius: failureEnabled ? '4px 0 0 4px' : '4px' }}
                                            text={`${failureText} ${(failureCursor.current?.length ?? 0) > 1 ? "Failures" : "Failure"}`}
                                            onClick={() => {
                                                if (failureCursor.current) handler.setSearchParam('phase', failureCursor.current.next());
                                            }} >
                                            {failureEnabled &&
                                                <Icon style={{ fontSize: 19, paddingLeft: 4, paddingRight: 0 }} iconName='ChevronDown' />
                                            }
                                        </DefaultButton>
                                    </TooltipHost>
                                    {failureEnabled &&
                                        <div style={{backgroundColor: failureButtonTextColor, height: 18, width: 1, position: 'absolute', right: -0.5, zIndex: 1 }} />
                                    }
                                </Stack>
                                {failureEnabled &&
                                    <TooltipHost content={'Navigate to previous failure'}>
                                        <IconButton
                                            disabled={!failureEnabled} className={failureEnabled ? eventStyles.failureButton : eventStyles.failureButtonDisabled}
                                            style={{ color: failureButtonTextColor, height: 28, fontSize: 12, padding: 2, borderRadius: '0 4px 4px 0' }}
                                            iconProps={{ iconName: 'ChevronUp' }}
                                            onClick={() => {
                                                if (failureCursor.current) handler.setSearchParam('phase', failureCursor.current.back());
                                            }} />
                                    </TooltipHost>
                                }
                            </Stack>

                            <Stack verticalAlign='center' style={{ height: '100%' }}>
                                <TooltipHost content='Filter phases'>
                                    <PhaseFilter phases={sessionDetails.phases}
                                        onChange={(items => {
                                            const lowerCaseItems = items.map(i => i.toLowerCase());
                                            const phases = sessionDetails.phases.filter(phase => phase.isMatch(lowerCaseItems))
                                            updateFilter(phases);
                                        })}/>
                                </TooltipHost>
                            </Stack>

                            <Stack style={{ paddingBottom: 4 }}>
                                <IconButton
                                    iconProps={{ iconName: 'Cancel' }}
                                    ariaLabel="Close phase view"
                                    onClick={onDismiss}
                                />
                            </Stack>
                        </Stack>
                        <Stack style={{ paddingTop: 3, paddingLeft: 16, paddingBottom: 3, paddingRight: 3, height: '100%', overflow: 'auto'}} grow>
                            <List
                                items={filteredPhases}
                                onRenderCell={onRenderCell}
                                getKey={(phase: TestPhaseStatus) => `phase-${phase.key}`}
                                ref={(list: List) => listRef.current = list}
                                />
                        </Stack>
                    </Stack>
                }     
            </Stack>
});