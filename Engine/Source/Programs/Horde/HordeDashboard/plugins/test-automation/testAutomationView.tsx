// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Stack, FontIcon, IComboBoxOption, IContextualMenuItem, IContextualMenuProps, Text, Spinner, SpinnerSize, Label, DefaultButton, ITag, TagPicker, IPickerItemProps, PrimaryButton, Modal, IconButton, TooltipHost, DirectionalHint, PivotItem, Pivot, mergeStyles } from "@fluentui/react";
import { Breadcrumbs } from "horde/components/Breadcrumbs";
import { TopNav } from "horde/components/TopNav";
import { getHordeStyling } from "horde/styles/Styles";
import { getHordeTheme } from "horde/styles/theme";
import { observer } from "mobx-react-lite";
import { useNavigate, useSearchParams } from "react-router-dom";
import React, { useEffect, useState, useCallback, useMemo } from "react";
import { projectStore } from 'horde/backend/ProjectStore';
import { NoMetaValue, TestDataHandler, TestDataVersionRegistrar, TestSessionDetails } from "./testData";
import { TestSummary } from "./testAutomationSummary";
import { localDateString, recordTeamViews, refreshTeamRecents, teamRecency } from "./teamRecents";
import { compareRecencyDesc, maxRecency } from "./teamStats";
import { TeamDetailsDialogHost, TeamSummaryStrip } from "./testAutomationTeamStrips";
import { getStatusColors, getStreamOptions, getTestSessionStatusColor, MultiOptionChooser, PhaseViewLink, SessionStatusBar, tagColors, testViewIcons, TestViewType } from "./testAutomationCommon";
import { getPhaseViewUrl } from "./testAutomationLinks";
import { TestPhasesView } from "./testAutomationPhaseView";
import { TestIssuesTrackerHost } from "./testAutomationIssue";
import { JobStepTestDataItem } from "./api";

import { TestDataV2 } from "./testDataV2Fetcher";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { TestAutomationHealth } from "./testAutomationHealth";
import { TestPhasesGridView } from "./testAutomationPhaseGridView";
import { TestTeamItem, testTeamHandler, TestTeamProxy } from "./testTeam";
import { ellipsis, TestTeamDetailsModal } from "./testAutomationTeam";
import { teamColorBorder } from "./testMetaBadges";
import { HubTeamListOptions, StoreKey, userStorage } from "./testAutomationUserStorage";
import { ConfirmationDialog } from "horde/components/ConfirmationDialog";
import { errorDialogStore } from "horde/components/error/ErrorStore";

const handler = new TestDataHandler();

// register TestDataV2 fetcher
TestDataVersionRegistrar.register(new TestDataV2);

const StreamChooser: React.FC = observer(() => {

    handler.subscribeToFilter();
    handler.subscribeToSearch();

    const stream = handler.filterState.stream;

    const teamsKey = (handler.filterState.testmeta?.get(TEAM_META_KEY) ?? []).join(",");

    // streams with tests for the selected teams, current one always listed
    const menuProps: IContextualMenuProps = useMemo(() => {
        const streams = handler.getStreamsWithTeams(teamsKey ? teamsKey.split(",") : undefined);
        if (stream && !streams.includes(stream)) {
            streams.push(stream);
        }
        return getStreamOptions(streams, (stream) => handler.selectStream(stream), stream);
    }, [stream, teamsKey]);
    
    return <Stack style={{ paddingBottom: 4 }} horizontal>
            <DefaultButton style={{ width: 220, textAlign: "left", height: 30, borderRadius: 6 }} menuProps={menuProps} text={stream ? projectStore.streamById(stream)?.fullname ?? stream : "Select a stream first"} />
        </Stack>   
});

const onRenderSuggestionsItem = (item: ITag) => {
    return <Stack style={{height: 24, padding: 4}}>
                <Text title={item.name} style={{textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', maxWidth: 300, fontSize: 12}}>{item.name}</Text>
            </Stack>
}

const onRenderItem = (props: IPickerItemProps<ITag>) => {
    const item = props.item;
    const isTag = item.name.startsWith("#");
    return <Stack style={{ marginTop: 2, marginLeft: 3 }} key={`picker_item_${item.name}`}>
                <PrimaryButton
                    iconProps={{ iconName: "Cancel", styles: { root: { fontSize: 12, margin: 0, padding: 0 } } }}
                    styles={{label: { textOverflow: 'ellipsis', overflow: 'hidden', whiteSpace: 'nowrap', minWidth: 0, maxWidth: 150, margin: 0, paddingLeft: 3 }}}
                    style={{ padding: 2, paddingLeft: 5, paddingRight: 5, fontSize: 12, height: "unset", backgroundColor: isTag ? tagColors.getTagColor(getTextFromTag(item)) : undefined }}
                    text={item.name}
                    title={item.name}
                    onClick={props.onRemoveItem} />
            </Stack>;
}

const getTextFromTag = (item: ITag) => item.name;
const getTagNameFromTag = (item: ITag) => item.name.substring(1);

const TestChooser: React.FC = observer(() => {
    
    handler.subscribeToFilter();
    handler.subscribeToSearch();

    const ctests: Set<string> = new Set<string>(handler.filterState.tests ?? []);
    const streamTests = handler.allStreamTestNames;

    const [testsSelection, setTestsSelection] = useState<Set<string>>(ctests);

    useEffect(() => {
        // keep input selection in sync
        if (testsSelection.size !== ctests.size || testsSelection.keys().some(s => !ctests.has(s))) {
            setTestsSelection(ctests);
        }
    }, [handler.searchUpdated]);

    const testNames: ITag[] = streamTests.map(t => ({key: `@${t.toLowerCase()}`, name: `@${t}`}));
    const filterSelectedTests = useCallback((filterText: string, _: ITag[]): ITag[] => {
        filterText = filterText.trim();
        if (filterText.length < 2) return [];
        const lowerText = filterText.toLowerCase();
        const closestNames = testNames.values().filter((tag) => (tag.key as string).indexOf(lowerText) >= 0).take(10).toArray();
        const isTagExist = closestNames.find((tag) => tag.key === lowerText);
        if (!isTagExist) closestNames.splice(0, 0, {key: lowerText, name: filterText});
        return closestNames;
    }, [handler.queryLoading, handler.searchUpdated]);

    const selectedItems: ITag[] = testsSelection.keys().toArray().map((key) => ({key: key.toLowerCase(), name: key} as ITag));

    return <Stack style={{ paddingBottom: 4 }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5 }}>Tests</Label>
            <Stack tokens={{ childrenGap: 6 }} style={{ paddingLeft: 4, width: 260 }}>
                <TagPicker
                    disabled={!streamTests.length}
                    styles={{ input: { height: 28, width: 40 }, itemsWrapper: { marginRight: 3, marginBottom: 2 } }}
                    onRenderItem={onRenderItem}
                    onRenderSuggestionsItem={onRenderSuggestionsItem}
                    removeButtonAriaLabel="Remove"
                    selectionAriaLabel="Selected tests"
                    selectedItems={selectedItems}
                    onResolveSuggestions={filterSelectedTests}
                    getTextFromItem={getTextFromTag}
                    onChange={(tags) => {
                        if (!!tags) {
                            const keys = tags!.map(getTextFromTag);
                            keys.forEach((key) => handler.addTest(key));
                            testsSelection.difference(new Set(keys)).values().forEach(key => handler.removeTest(key));
                        } else {
                            testsSelection.values().forEach(key => handler.removeTest(key));
                        }
                        setTestsSelection(new Set(handler.filterState.tests ?? []));
                    }}
                />                
            </Stack>
        </Stack>
});

const TagChooser: React.FC = observer(() => {
    
    handler.subscribeToFilter();
    handler.subscribeToSearch();

    const ctags: Set<string> = new Set<string>(handler.filterState.tags ?? []);
    const streamTags = handler.allStreamTestTags;

    const [tagsSelection, setTagsSelection] = useState<Set<string>>(ctags);

    useEffect(() => {
        // keep input selection in sync
        if (tagsSelection.size !== ctags.size || tagsSelection.keys().some(s => !ctags.has(s))) {
            setTagsSelection(ctags);
        }
    }, [handler.searchUpdated]);

    const testTags: ITag[] = streamTags.map(t => ({key: t.toLowerCase(), name: `#${t}`}));
    const filterSelectedTags = useCallback((filterText: string, _: ITag[]): ITag[] => {
        filterText = filterText.trim();
        if (filterText.startsWith("#")) filterText = filterText.substring(1);
        if (filterText.length < 2) return [];
        const lowerText = filterText.toLowerCase();
        const closestTags = testTags.values().filter((tag) => (tag.key as string).indexOf(lowerText) >= 0).take(10).toArray();
        return closestTags;
    }, [handler.queryLoading, handler.searchUpdated]);

    const selectedItems: ITag[] = tagsSelection.keys().toArray().map((key) => ({key: key.toLowerCase(), name: `#${key}`} as ITag));

    return <Stack style={{ paddingBottom: 4 }} horizontal>
            <Label style={{ paddingTop: 5, paddingRight: 5 }}>Tags</Label>
            <Stack tokens={{ childrenGap: 6 }} style={{ paddingLeft: 4, width: 260 }}>
                <TagPicker
                    disabled={!handler.stream}
                    styles={{ input: { height: 28, width: 40 }, itemsWrapper: { marginRight: 3, marginBottom: 2 } }}
                    onRenderItem={onRenderItem}
                    onRenderSuggestionsItem={onRenderSuggestionsItem}
                    removeButtonAriaLabel="Remove"
                    selectionAriaLabel="Selected tags"
                    selectedItems={selectedItems}
                    onResolveSuggestions={filterSelectedTags}
                    getTextFromItem={getTagNameFromTag}
                    onChange={(tags) => {
                        if (!!tags) {
                            const keys = tags!.map(getTagNameFromTag);
                            keys.forEach((key) => handler.addTag(key));
                            tagsSelection.difference(new Set(keys)).values().forEach(key => handler.removeTag(key));
                        } else {
                            tagsSelection.values().forEach(key => handler.removeTag(key));
                        }
                        setTagsSelection(new Set(handler.filterState.tags ?? []));
                    }}
                />                
            </Stack>
        </Stack>
});

// teams are picked from the sidebar, not the filter bar
const TEAM_META_KEY = "team";

enum MetaType {
    Session = "Session",
    Test = "Test",
}

const MetaKeyChooser: React.FC<{ onUpdateKey: (key: string) => void }> = observer(({ onUpdateKey }) => {

    handler.subscribeToFilter();
    handler.subscribeToSearch();

    const cmetakeys: Set<string> = new Set(handler.filterState.metadata?.keys() ?? []);
    const streamMetadataKeys = handler.allStreamMetadataKeys;

    const ctestmetakeys: Set<string> = new Set(handler.filterState.testmeta?.keys() ?? []);
    const streamTestMetaKeys = handler.allStreamTestMetaKeys.filter(k => k !== TEAM_META_KEY);

    const options: IContextualMenuItem[] = [];
    streamMetadataKeys.forEach(a => {
        if (cmetakeys.has(a)) {
            return;
        }
        options.push({
            key: `metakey_${a}`, text: a, data: MetaType.Session, onClick: () => {
                onUpdateKey(a);
            }
        });
    });
    streamTestMetaKeys.forEach(a => {
        if (ctestmetakeys.has(a)) {
            return;
        }
        options.push({
            key: `tmetakey_${a}`, text: a.charAt(0).toUpperCase()+a.slice(1), data: MetaType.Test, onClick: () => {
                onUpdateKey(a);
            }
        });
    });
    options.sort((a, b) => a.text!.localeCompare(b.text!));

    const menuProps: IContextualMenuProps = {
        shouldFocusOnMount: true,
        subMenuHoverDelay: 0,
        items: options,
    };

    const { modeColors } = getHordeStyling();
    const activeStyle = { color: modeColors.text };

    // menu only opens on icon click
    return <Stack style={{ paddingBottom: 4 }} horizontal horizontalAlign="end">
                <IconButton title="More filters" iconProps={{ iconName: "AddTo" }} menuIconProps={{ style: { display: "none" } }}
                    styles={{
                        root: { height: 30, borderRadius: 6 },
                        rootHovered: activeStyle, rootPressed: activeStyle, rootExpanded: activeStyle, rootChecked: activeStyle,
                        icon: activeStyle, iconHovered: activeStyle, iconPressed: activeStyle, iconExpanded: activeStyle
                    }}
                    menuProps={menuProps} disabled={!streamMetadataKeys.length} />
            </Stack>
});

const MetaValueChooser: React.FC<{ metakey: string, onRemove: (key: string) => void }> = observer(({ metakey, onRemove }) => {

    handler.subscribeToFilter();
    handler.subscribeToSearch();

    const metaType = handler.allStreamTestMetaKeys.includes(metakey)? MetaType.Test : MetaType.Session;
    const state = metaType === MetaType.Test? handler.filterState.testmeta : handler.filterState.metadata;

    const cmetavalues: Set<string> = new Set(state?.get(metakey) ?? []);
    const metavalues = metaType === MetaType.Test? handler.getAllStreamTestMetaValues(metakey) : handler.getAllStreamMetadataValues(metakey);

    const addMeta = metaType === MetaType.Test? (key: string, value: string) => handler.addTestMeta(key, value) : (key: string, value: string) => handler.addMetadata(key,value);
    const removeMeta = metaType === MetaType.Test? (key: string, value?: string) => handler.removeTestMeta(key, value) : (key: string, value: string) => handler.removeMetadata(key, value);

    let options: IComboBoxOption[] = !!metavalues.length ? metavalues.map(t => { return { key: t, text: t } }) : cmetavalues.keys().toArray().map(t => { return { key: t, text: `! ${t}` } });
    const diffmetavalues = cmetavalues.difference(new Set(metavalues));
    if (!!metavalues.length && diffmetavalues.size > 0) {
        options = options.concat(diffmetavalues.keys().toArray().map(t => { return {key: t , text: `! ${t}`} })).sort((a, b) => (a.key as string).localeCompare(b.key as string));
    }
    const noMatch = !metavalues.length || (cmetavalues.size > 0 && diffmetavalues.size === cmetavalues.size);

    return <TooltipHost
            content={noMatch ? "meta key or value(s) missing in this stream" : undefined}
            directionalHint={DirectionalHint.rightCenter}>
                <Stack style={{ paddingBottom: 4 }} horizontal>
                <Label style={{ paddingTop: 5, paddingRight: 5 }}>{metakey.charAt(0).toUpperCase()+metakey.slice(1)}</Label>
                <Stack style={{ width: 220, borderWidth: 1, borderStyle: "solid", borderColor: noMatch ? getStatusColors().get(StatusColor.Failure) : "transparent" }}>
                    <MultiOptionChooser liveUpdate style={{height: 28}} options={options} initialSelection={cmetavalues.keys().toArray()} disabled={!metavalues.length}
                        updateKeys={(keys) => {
                            keys.forEach(t => {
                                if (!cmetavalues.has(t)) addMeta(metakey, t);
                            });
                            cmetavalues.forEach(t => {
                                if (!keys.includes(t)) removeMeta(metakey, t);
                            });
                        }} />
                </Stack>
                <DefaultButton style={{ minWidth: 0, fontSize: 11, padding: 5, height: 30 }} title="remove filter"
                        onClick={() => {
                            if (state?.keys().some((key) => key === metakey)) {
                                removeMeta(metakey);
                            }
                            onRemove(metakey);
                        }}>
                    <FontIcon iconName="CalculatorMultiply" />
                </DefaultButton>
            </Stack>
        </TooltipHost>
});

type TeamEntry = { key: string, label: string, team?: TestTeamProxy, variants: string[], inStream: boolean };
type TeamGroup = { key: string, label: string, entries: TeamEntry[] };

const NO_TEAM_KEY = "none";
const teamButtonStyles = { rootHovered: { backgroundColor: "rgba(128, 128, 128, 0.3)" }, rootChecked: { backgroundColor: "rgba(128, 128, 128, 0.5)" }, rootCheckedHovered: { backgroundColor: "rgba(128, 128, 128, 0.55)" } };
// edit icon on hover or keyboard focus only
const teamRowClass = mergeStyles({ position: 'relative', selectors: { ':hover .team-edit, .team-edit:focus-visible': { opacity: 1 } } });
// group count on hover only
const teamGroupClass = mergeStyles({ selectors: { ':hover .team-count': { opacity: 1 } } });

const TestAutomationSidebarLeft: React.FC = observer(() => {

    handler.subscribeToSearch();
    handler.subscribeToFilter();
    testTeamHandler.subscribeToIndexUpdate();

    const view = (handler.getSearchParam("view") as string | undefined) ?? TestViewType.Summary;
    const { hordeClasses, modeColors } = getHordeStyling();
    const theme = getHordeTheme();

    const [teamDialog, setTeamDialog] = useState<{ item?: TestTeamItem, registerText?: string }>({});
    const [expanded, setExpanded] = useState<Set<string>>(() => new Set(userStorage.getItem(StoreKey.HubTeamGroupsExpanded) ?? []));
    const [teamOptions, setTeamOptions] = useState<HubTeamListOptions>(() => userStorage.getItem(StoreKey.HubTeamListOptions) ?? {});
    const setTeamOption = (patch: HubTeamListOptions) => {
        const next = { ...teamOptions, ...patch };
        setTeamOptions(next);
        userStorage.setItem(StoreKey.HubTeamListOptions, next);
    };
    const showNoResult = !!teamOptions.showNoResult;
    // once per mount
    useState(refreshTeamRecents);

    const selectedTeams = handler.filterState.testmeta?.get(TEAM_META_KEY) ?? [];
    const selectedLower = new Set(selectedTeams.map(t => t.toLowerCase()));
    const hasNoTeamTests = handler.streamHasTestsMissingMeta(TEAM_META_KEY);
    const isNone = (t: string) => t.toLowerCase() === NoMetaValue;

    // raw texts of one registered team merge into its entry
    const entries: TeamEntry[] = [];
    const entriesByKey = new Map<string, TeamEntry>();
    const addEntry = (text: string, inStream: boolean) => {
        const team = testTeamHandler.resolve(text);
        const key = team ? `id:${team.id}` : `loose:${text.toLowerCase()}`;
        let entry = entriesByKey.get(key);
        if (!entry) {
            entry = { key, label: team?.name ?? text, team, variants: [], inStream };
            entriesByKey.set(key, entry);
            entries.push(entry);
        }
        if (!entry.variants.some(v => v.toLowerCase() === text.toLowerCase())) {
            entry.variants.push(text);
        }
    };
    handler.getAllStreamTestMetaValues(TEAM_META_KEY).forEach(text => addEntry(text, true));
    testTeamHandler.all.forEach(team => { if (!entriesByKey.has(`id:${team.id}`)) addEntry(team.name, false); });
    selectedTeams.filter(t => !isNone(t)).forEach(text => addEntry(text, false));
    if (hasNoTeamTests || selectedTeams.some(isNone)) {
        entries.push({ key: NO_TEAM_KEY, label: "No team", variants: [NoMetaValue], inStream: hasNoTeamTests });
    }

    const isSelected = (e: TeamEntry) => e.variants.some(v => selectedLower.has(v.toLowerCase()));
    // only a loose selection can be missing
    const isMissing = (e: TeamEntry) => isSelected(e) && !e.inStream && !e.team;
    // missing teams first, teams without results in this stream last
    const noResultTeams = handler.streamTeamsWithoutResults;
    const isDemoted = (e: TeamEntry) => e.key !== NO_TEAM_KEY && !isMissing(e) && (!e.inStream || e.variants.every(v => noResultTeams.has(v.toLowerCase())));
    // "No team" sits between results and no results
    const rank = (e: TeamEntry) => e.key === NO_TEAM_KEY ? (isMissing(e) ? 0.5 : 1.5) : isMissing(e) ? 0 : isDemoted(e) ? 2 : 1;
    const recencyOf = (e: TeamEntry) => teamRecency(e.team);
    const compare = (a: TeamEntry, b: TeamEntry) =>
        rank(a) - rank(b) || compareRecencyDesc(recencyOf(a), recencyOf(b)) || a.label.localeCompare(b.label);
    // teams without results hide unless selected or the option is on
    const isVisible = (e: TeamEntry) => showNoResult || isSelected(e) || !isDemoted(e);

    // categories are case-insensitive, teams without one stay flat
    const groupsByKey = new Map<string, TeamGroup>();
    const flat: TeamEntry[] = [];
    entries.filter(isVisible).forEach(e => {
        const category = e.team?.category?.trim();
        if (!category) {
            flat.push(e);
            return;
        }
        const key = category.toLowerCase();
        let group = groupsByKey.get(key);
        if (!group) {
            group = { key, label: category, entries: [] };
            groupsByKey.set(key, group);
        }
        group.entries.push(e);
    });
    groupsByKey.forEach(g => {
        // spelling of the first team by name
        g.label = g.entries.slice().sort((a, b) => a.label.localeCompare(b.label))[0].team!.category!.trim();
        g.entries.sort(compare);
    });
    const groupRecency = (g: TeamGroup) => maxRecency(g.entries.map(recencyOf));
    const groups = Array.from(groupsByKey.values())
        .sort((a, b) => compareRecencyDesc(groupRecency(a), groupRecency(b)) || a.label.localeCompare(b.label));
    flat.sort(compare);

    // "No team" is exclusive with real teams
    const select = (list: TeamEntry[]) => {
        const clearing = selectedTeams.length > 0 && (list.some(e => e.key === NO_TEAM_KEY) || selectedTeams.some(isNone));
        if (clearing) {
            handler.removeTestMeta(TEAM_META_KEY);
        }
        list.filter(e => clearing || !isSelected(e)).forEach(e => e.variants.forEach(v => handler.addTestMeta(TEAM_META_KEY, v)));
    };
    const deselect = (list: TeamEntry[]) => {
        const lower = new Set(list.flatMap(e => e.variants.map(v => v.toLowerCase())));
        selectedTeams.filter(t => lower.has(t.toLowerCase())).forEach(t => handler.removeTestMeta(TEAM_META_KEY, t));
    };
    const toggle = (e: TeamEntry) => isSelected(e) ? deselect([e]) : select([e]);
    // double click selects only that entry or group
    const selectOnly = (list: TeamEntry[]) => {
        if (handler.filterState.testmeta?.has(TEAM_META_KEY)) {
            handler.removeTestMeta(TEAM_META_KEY);
        }
        list.forEach(e => e.variants.forEach(v => handler.addTestMeta(TEAM_META_KEY, v)));
    };

    const persistExpanded = (next: Set<string>) => {
        setExpanded(next);
        userStorage.setItem(StoreKey.HubTeamGroupsExpanded, Array.from(next));
    };
    const toggleExpanded = (key: string) => {
        const next = new Set(expanded);
        if (!next.delete(key)) {
            next.add(key);
        }
        persistExpanded(next);
    };
    const expand = (keys: string[]) => {
        const collapsed = keys.filter(k => !expanded.has(k));
        if (collapsed.length) {
            persistExpanded(new Set([...expanded, ...collapsed]));
        }
    };

    // expand on selection change or teams load, a manual collapse holds otherwise
    const selectionKey = Array.from(selectedLower).sort().join(",");
    const teamsQueried = testTeamHandler.queried;
    useEffect(() => {
        expand(groups.filter(g => g.entries.some(isSelected)).map(g => g.key));
    }, [selectionKey, teamsQueried]);

    // today is a dependency so a hub left open records past midnight
    const viewedIds = entries.filter(e => e.team?.id && isSelected(e)).map(e => e.team!.id!).sort();
    const viewedKey = viewedIds.join(",");
    const today = localDateString(new Date());
    useEffect(() => {
        if (viewedIds.length) {
            recordTeamViews(viewedIds, today);
        }
    }, [viewedKey, today]);

    const groupAllSelected = (g: TeamGroup) => g.entries.every(isSelected);
    // a second click on a fully selected group deselects it
    const toggleGroup = (g: TeamGroup) => {
        expand([g.key]);
        if (groupAllSelected(g)) {
            deselect(g.entries);
        } else {
            select(g.entries);
        }
    };

    const openTeam = (e: TeamEntry) => {
        if (e.team) {
            setTeamDialog({ item: new TestTeamItem(e.team, handler) });
        } else {
            setTeamDialog({ registerText: e.variants[0] });
        }
    };

    // a new team is selected so it shows, "No team" is exclusive
    const selectTeamText = (text: string) => {
        if (handler.filterState.testmeta?.get(TEAM_META_KEY)?.some(isNone)) {
            handler.removeTestMeta(TEAM_META_KEY);
        }
        handler.addTestMeta(TEAM_META_KEY, text);
    };

    // same commit path as the +
    const registerLoose = async (text: string) => {
        setTeamDialog({});
        const item = new TestTeamItem(undefined, handler);
        item.name = text;
        if (await item.commitTransaction()) {
            selectTeamText(item.proxy?.name ?? text);
            setTeamDialog({ item });
        } else {
            errorDialogStore.set({ title: "Failed to register team", message: item.lastError ?? "Request failed." }, true);
        }
    };

    const activeStyle = { color: modeColors.text };
    const teamHeaderButtonStyles = {
        root: { height: 30, borderRadius: 6 },
        rootHovered: activeStyle, rootPressed: activeStyle, rootExpanded: activeStyle, rootChecked: activeStyle,
        icon: activeStyle, iconHovered: activeStyle, iconPressed: activeStyle, iconExpanded: activeStyle
    };
    const failureColor = getStatusColors().get(StatusColor.Failure);

    const renderEntry = (e: TeamEntry, indent?: boolean) => {
        const none = e.key === NO_TEAM_KEY;
        const missing = isMissing(e);
        const demoted = isDemoted(e);
        const selected = isSelected(e);
        // team color faded until selected, loose teams use the theme color
        const borderLeft = missing ? `4px solid ${failureColor}`
            : none ? `4px solid ${getStatusColors().get(StatusColor.Warnings)}`
            : e.team?.color ? teamColorBorder(e.team.color, !selected)
            : selected ? `4px solid ${theme.palette.themePrimary}` : teamColorBorder();
        return <div key={`team_${e.key}`} className={teamRowClass} style={{ paddingLeft: indent ? 16 : 0 }}>
            <TooltipHost content={missing ? "meta key or value(s) missing in this stream" : !e.inStream ? "no tests in this stream" : undefined} directionalHint={DirectionalHint.rightCenter}>
                <DefaultButton text={e.label} title={missing ? undefined : e.label}
                    onRenderText={() => <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 6 }} style={{ width: '100%', minWidth: 0 }}>
                        <span style={{ ...ellipsis, flexGrow: 1, textAlign: 'left' }}>{e.label}</span>
                        {(missing || none) && <FontIcon iconName="Warning" style={{ fontSize: 11, color: getStatusColors().get(missing ? StatusColor.Failure : StatusColor.Warnings) }} />}
                    </Stack>}
                    styles={{ ...teamButtonStyles, label: { margin: 0, minWidth: 0, width: '100%' }, root: { width: '100%', textAlign: 'left', backgroundColor: 'transparent', borderRadius: 6, paddingRight: none ? undefined : 28, opacity: demoted ? 0.55 : undefined, color: demoted ? theme.palette.neutralTertiary : undefined, border: missing ? `1px solid ${failureColor}` : 'none', borderLeft } }}
                    checked={selected} onClick={() => toggle(e)} onDoubleClick={() => selectOnly([e])} />
            </TooltipHost>
            {!none &&
                <IconButton className="team-edit" iconProps={{ iconName: "Edit", style: { fontSize: 12 } }} title={e.team ? "Edit team" : "Register team"} ariaLabel={e.team ? "Edit team" : "Register team"}
                    styles={{ root: { position: 'absolute', right: 2, top: 4, width: 24, height: 24, borderRadius: 6, opacity: 0 } }}
                    onClick={(ev) => { ev.stopPropagation(); (document.activeElement as HTMLElement | null)?.blur(); openTeam(e); }} onDoubleClick={(ev) => ev.stopPropagation()} />
            }
        </div>;
    };

    const renderGroup = (g: TeamGroup) => {
        const open = expanded.has(g.key);
        const all = groupAllSelected(g);
        return <Stack key={`group_${g.key}`}>
            <Stack horizontal verticalAlign="center" className={teamGroupClass}>
                <DefaultButton text={g.label} title={`${g.label}: ${g.entries.length} team${g.entries.length > 1 ? "s" : ""}`}
                    onRenderText={() => <Stack horizontal verticalAlign="center" style={{ width: '100%', minWidth: 0 }}>
                        <span style={{ ...ellipsis, flexGrow: 1, textAlign: 'left', fontWeight: 600 }}>{g.label}</span>
                        <span className="team-count" style={{ fontSize: 11, color: theme.palette.neutralTertiary, paddingLeft: 6, opacity: 0 }}>{g.entries.length}</span>
                    </Stack>}
                    styles={{ ...teamButtonStyles, label: { margin: 0, minWidth: 0, width: '100%' }, root: { flexGrow: 1, minWidth: 0, textAlign: 'left', backgroundColor: 'transparent', borderRadius: 6, border: 'none', borderLeft: all ? `4px solid ${theme.palette.themePrimary}` : teamColorBorder() } }}
                    checked={all} onClick={() => toggleGroup(g)} onDoubleClick={() => { expand([g.key]); selectOnly(g.entries); }} />
                <IconButton iconProps={{ iconName: open ? "ChevronDown" : "ChevronRight", style: { fontSize: 10 } }} title={open ? "collapse" : "expand"} ariaLabel={open ? "collapse" : "expand"}
                    styles={{ root: { width: 24, height: 32, borderRadius: 6 } }}
                    onClick={(ev) => { ev.stopPropagation(); toggleExpanded(g.key); }} onDoubleClick={(ev) => ev.stopPropagation()} />
            </Stack>
            {open && g.entries.map(e => renderEntry(e, true))}
        </Stack>;
    };

    return <Stack style={{ width: 250, flexShrink: 0, marginRight: 18, minHeight: 0, maxHeight: "100%", overflow: "hidden" }} className={hordeClasses.modal}>
            {!!teamDialog.registerText &&
                <ConfirmationDialog isOpen={true} title="Register team" subText={`Register '${teamDialog.registerText}' as a team? You become an owner.`}
                    confirmText="Register" cancelText="Cancel"
                    onConfirm={() => { registerLoose(teamDialog.registerText!); }} onCancel={() => setTeamDialog({})} />
            }
            {!!teamDialog.item && <TestTeamDetailsModal item={teamDialog.item} onDismiss={() => setTeamDialog({})} onRegistered={(team) => selectTeamText(team.name)} />}
            <Pivot styles={{ root: { height: 32 }, link: { height: 32, lineHeight: 32 }, linkIsSelected: { height: 32, lineHeight: 32 } }} selectedKey={view} onLinkClick={(item) => {handler.setSearchParam("view", item?.props?.itemKey ?? TestViewType.Summary)}}>
                <PivotItem headerText="Latest Status" itemKey={TestViewType.Summary} itemIcon={testViewIcons.get(TestViewType.Summary)} />
                <PivotItem headerText="Health" itemKey={TestViewType.Health} itemIcon={testViewIcons.get(TestViewType.Health)} />
            </Pivot>
            {!!handler.stream && <Stack grow style={{ paddingTop: 12, minHeight: 0 }}>
                <Stack horizontal verticalAlign="center" horizontalAlign="space-between">
                    <Label><FontIcon iconName="Family" style={{ fontSize: 13, marginRight: 6, verticalAlign: 'middle' }} />Teams</Label>
                    <Stack horizontal verticalAlign="center">
                        <IconButton title="Register a team" ariaLabel="Register a team" iconProps={{ iconName: "AddTo" }}
                            styles={teamHeaderButtonStyles}
                            onClick={() => setTeamDialog({ item: new TestTeamItem(undefined, handler) })} />
                        <IconButton title="Team list options" ariaLabel="Team list options" iconProps={{ iconName: "MoreVertical" }} menuIconProps={{ style: { display: "none" } }}
                            styles={{ ...teamHeaderButtonStyles, root: { ...teamHeaderButtonStyles.root, opacity: 0.75 }, rootHovered: { ...activeStyle, opacity: 1 }, rootExpanded: { ...activeStyle, opacity: 1 } }}
                            menuProps={{
                                // canCheck shows nothing when off
                                items: [
                                    { key: "showNoResult", text: "Show teams with no result", iconProps: { iconName: showNoResult ? "CheckboxComposite" : "Checkbox" }, onClick: () => setTeamOption({ showNoResult: !showNoResult }) }
                                ],
                                directionalHint: DirectionalHint.rightTopEdge,
                                calloutProps: { styles: { root: { border: "1px solid rgba(128, 128, 128, 0.35)", borderRadius: 4 } } }
                            }} />
                    </Stack>
                </Stack>
                <Stack grow style={{ minHeight: 0, overflowY: "auto" }}>
                    {groups.map(renderGroup)}
                    {flat.map(e => renderEntry(e))}
                </Stack>
            </Stack>}
        </Stack>
});

const TestAutomationFilterBar: React.FC = observer(() => {

    handler.subscribeToFilter();
    let filterMetaKeys = handler.filterState.metadata?.keys().toArray() ?? [];
    filterMetaKeys = filterMetaKeys.concat(handler.filterState.testmeta?.keys().filter(k => k !== TEAM_META_KEY).toArray() ?? []);
    filterMetaKeys.sort((a, b) => a.localeCompare(b));

    const [metaKeys, setMetaKeys] = useState<string[]>(filterMetaKeys);
    const { hordeClasses } = getHordeStyling();

    const updateMetaKey = useCallback((key: string) => {
        const idx = metaKeys.indexOf(key);
        if (idx < 0) {
            metaKeys.push(key);
        } else {
            metaKeys.splice(idx, 1);
        }
        setMetaKeys([...metaKeys]);
    }, [metaKeys]);

    useEffect(() => {
        // keep search filter in sync
        if (metaKeys.toString() !== filterMetaKeys.toString()) {
            setMetaKeys(filterMetaKeys);
        }
    }, [handler.searchUpdated]);

   return <Stack className={hordeClasses.modal} style={{ paddingBottom: 8 }}>
            <Stack horizontal wrap verticalAlign="start" tokens={{ childrenGap: 16 }}>
                <StreamChooser key="chooser_stream" />
                <TestChooser key="chooser_test" />
                <TagChooser key="chooser_tag" />
                {!!metaKeys.length && metaKeys.map((key) => <MetaValueChooser key={`chooser_meta_${key}`} metakey={key} onRemove={updateMetaKey} />)}
                <MetaKeyChooser key="chooser_meta" onUpdateKey={updateMetaKey} />
            </Stack>
        </Stack>
});

const TestAutomationPanel: React.FC = observer(() => {

    if (handler.queryLoading) {
        return <Stack horizontalAlign='center' style={{ paddingTop: 24, width: "100%" }} tokens={{childrenGap: 8}}>
                    <Text style={{ fontSize: 24 }}>Loading Data</Text>
                    <Spinner size={SpinnerSize.large} />
                </Stack>
    }

    handler.subscribeToSearch();

    if (!handler.selectedStatusStream) {
        return null;
    }

    const status = handler.filteredTests;
    const view = handler.getSearchParam("view") as string | undefined ?? "0";
    const hasMissing = !!handler.filteredTestsWithoutResults.length;

    return <Stack grow>
                { !status.length && !hasMissing &&
                    <Stack grow horizontalAlign='center' style={{ paddingTop: 24 }}>
                        <Text style={{ fontSize: 24 }}>No Results</Text>
                    </Stack>
                }
                { (!!status.length || hasMissing) && view === "0" &&
                    <><TeamSummaryStrip handler={handler} /><TestSummary handler={handler} /></>
                }
                { (!!status.length || hasMissing) && view === "1" &&
                    <TestAutomationHealth handler={handler} />
                }
            </Stack>

});

const JobStepTestsSelectionModal: React.FC<{ jobId: string, stepId: string }> = ({ jobId, stepId }) => {
    const navigate = useNavigate();
    const [tests, setTests] = useState<(JobStepTestDataItem & {details?: TestSessionDetails})[]>();

    const loadTestData = async (tests: JobStepTestDataItem[]) => {
        const testWithDetails: (JobStepTestDataItem & {details?: TestSessionDetails})[] = [];
        for (const test of tests) {
            const sessionDetails = await handler.queryTestData(test.testDataId);
            testWithDetails.push({...test, details: sessionDetails});
        }

        return testWithDetails;
    }

    useEffect(() => {
        handler.queryJobStepTestData(jobId, stepId).then(tests => {
            if (!!tests && tests.length === 1) {
                // if only one item, redirect automatically
                navigate(`?session=${tests[0].testDataId}`, {replace: true});
            } else {
                const selection = tests ?? [];
                if (selection.length > 0) {
                    loadTestData(selection).then(detailedList => setTests(detailedList));
                } else {
                    setTests(selection);
                }
            }
        })
    }, []);

    const color = dashboard.darktheme ? "rgba(255, 255, 255, 0.1)" : "rgba(0, 0, 0, 0.1)";

    return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 1134, hasBeenOpened: false, top: "200px", position: "absolute" } }} onDismiss={() => navigate(-1)} >
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack><Text style={{ paddingLeft: 8, fontSize: 16, fontWeight: 600 }}>Test Reports</Text></Stack>
                    <Stack grow />
                    <Stack style={{ paddingBottom: 4 }}>
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={() => navigate(-1)}
                        />
                    </Stack>
                </Stack>
                <Stack tokens={{ childrenGap: 9 }} style={{ padding: 24, overflow: "auto", maxHeight: 'calc(100vh - 300px)'}}>
                    {!tests &&
                        <Stack horizontalAlign='center' style={{ paddingTop: 24, width: "100%" }}>
                            <Spinner size={SpinnerSize.large} />
                        </Stack>
                    }
                    {!!tests && tests.length > 0 &&
                        tests.map((test, i) =>  <PhaseViewLink key={`${test.testKey}-${i}`} href={getPhaseViewUrl(test.testDataId)} onNavigate={() => navigate(`?session=${test.testDataId}`)} style={{ display: 'block', textDecoration: 'none', color: 'inherit' }}>
                            <Stack tokens={{childrenGap: 15}} horizontal verticalAlign="end"
                                                styles={{root: {borderBottom: `1px solid ${color}`, padding: '8px 2px', cursor: 'pointer', selectors: {':hover': {backgroundColor: color}}}}}>
                                                <Stack horizontal verticalAlign="center">
                                                    {!!test.details &&
                                                        <Stack style={{ paddingLeft: 0, paddingTop: 1, paddingRight: 4 }}>
                                                            <FontIcon style={{ fontSize: 11, color: getTestSessionStatusColor(test.details) }} iconName="Square" />
                                                        </Stack>
                                                    }
                                                    <Stack>
                                                        <Text style={{ whiteSpace: 'nowrap' }} >{test.testName}{!!test.details?.meta && <span> - {test.details.meta.getValues().join(' / ')}</span>}</Text>                                                        
                                                    </Stack>
                                                </Stack>
                                                <Stack>{!!test.details && SessionStatusBar(test.details, 200, 10)}</Stack>
                                            </Stack>
                        </PhaseViewLink>)
                    }
                    {!!tests && tests.length === 0 &&
                        <Text>No report found</Text>
                    }
                </Stack>
            </Stack>
        </Modal>
}

export const TestAutomationView: React.FC = () => {
   const navigate = useNavigate();

    const [searchParams, setSearchParams] = useSearchParams();
    const [initialized, setInitialized] = useState(false);

    const testDataId = searchParams.get('session');
    const testId = searchParams.get('grid');
    const issuesTestId = searchParams.get('issues');
    const jobId = searchParams.get('job');
    const stepId = searchParams.get('step');

    useEffect(() => {
        testTeamHandler.query();
        handler.initialize(searchParams.toString(), (search: string, replace?: boolean) => {setSearchParams(search, {replace: replace})}).then(() => {setInitialized(true)});
        return () => {
            handler.clear();
            setInitialized(false); // for dev env
        };
    }, []);

    useEffect(() => {
        initialized && handler.syncSearchParam(searchParams.toString());
    }, [searchParams]);

    useEffect(() => {
        const allTags = handler.allStreamTestTags;
        tagColors.setTagColors(allTags);
    }, [handler.stream]);

    const { hordeClasses, modeColors } = getHordeStyling();

    const testAutomationHubDocs = "/docs/Config/TestAutomationHub.md";

    return <Stack className={hordeClasses.horde} key="key_test_automation_hub">
                <TopNav />
                <Breadcrumbs items={[{ text: 'Test Automation Hub' }]} />
                <Stack grow style={{ padding: 12, backgroundColor: modeColors.background, height: 'calc(100vh - 136px)', overflow: 'auto'} } horizontalAlign='center'>
                    {initialized && !!jobId && !!stepId &&
                        <JobStepTestsSelectionModal jobId={jobId} stepId={stepId} />
                    }
                    {initialized && !!issuesTestId && !!handler.stream && (!!testDataId || !!testId || (searchParams.get('view') ?? TestViewType.Summary) === TestViewType.Summary) &&
                        <TestIssuesTrackerHost handler={handler} />
                    }
                    {initialized && !!testDataId &&
                        <TestPhasesView testDataId={testDataId} handler={handler} />
                    }
                    {initialized && !!handler.stream && !!testId && !testDataId &&
                        <TestPhasesGridView testId={testId} handler={handler}
                            onDismiss={() => {
                                handler.removeSearchParam('grid');
                                handler.removeSearchParam('metagrid');
                                handler.removeSearchParam('gridfilter');
                            }} />
                    }
                    {initialized && !testDataId && !testId  && !!handler.availableStreams.length &&
                        <Stack horizontal grow style={{ width: '100%', height: 'calc(100vh - 162px)' }}>
                            <TeamDetailsDialogHost/>
                            <TestAutomationSidebarLeft/>
                            <Stack grow style={{ minWidth: 0 }}>
                                <TestAutomationFilterBar/>
                                <Stack style={{ minHeight: 0, overflow: 'auto' }} grow>
                                    <TestAutomationPanel/>
                                </Stack>
                            </Stack>
                        </Stack>
                    }
                    {initialized && handler.loaded && !testDataId && !testId && !handler.availableStreams.length &&
                        <Stack horizontal style={{ width: 1440, paddingTop: 30 }} tokens={{ childrenGap: 6 }} horizontalAlign="center">
                            <Text variant="mediumPlus">No test metadata found, for more information please see</Text>
                            <a href={testAutomationHubDocs} style={{ fontSize: "18px", "cursor": "pointer" }}
                                onClick={(ev) => {
                                    ev.preventDefault();
                                    ev.stopPropagation();
                                    navigate(testAutomationHubDocs);
                                }}> test automation hub documentation.</a>
                        </Stack>
                    }
                </Stack>
            </Stack>
}