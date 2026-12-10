// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Callout, ColorPicker, ComboBox, DefaultButton, DirectionalHint, FocusTrapCallout, FocusZone, FocusZoneTabbableElements, FontIcon, ICalloutProps, IColor, IComboBoxOption, IconButton, IPickerItemProps, ITag, Label, Link, MessageBar, MessageBarType, Modal, PrimaryButton, SearchBox, Spinner, SpinnerSize, Stack, TagPicker, Text, TextField } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import { Fragment, useEffect, useRef, useState } from "react";
import { getHordeStyling } from "horde/styles/Styles";
import { getHordeTheme } from "horde/styles/theme";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { ConfirmationDialog } from "horde/components/ConfirmationDialog";
import { randomTeamColor, teamKey, TestTeamItem, testTeamHandler, TestTeamProxy } from "./testTeam";
import { getStatusColors, SameNameMetaMask, UserPickerModal } from "./testAutomationCommon";
import { booleanColors, usersInfoCache } from "./testHealthData";
import { TestDataHandler, TestNameRef } from "./testData";
import { TestNameHoverCard } from "./testNameHoverCard";
import { teamColorBorder, withAlpha } from "./testMetaBadges";
import { matchedTags, parseSearch, rankSearch } from "./testSearch";
import { indexStreamTests, otherStreamsHints } from "./testCatalog";
import { projectStore } from "horde/backend/ProjectStore";

export const ellipsis = { overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' } as const;

// clicks in nested Fluent popups count as inside
const isInsideNestedFluentPopup = (ev: Event): boolean => {
    const target = ev.target;
    return target instanceof Element && !!target.closest('.ms-Callout, .ms-Suggestions-container');
};

const activeRowColor = 'rgba(128, 128, 128, 0.2)';

// arrows move the highlight from the initial row, the caller acts on Enter
const useListNavigation = (count: number, initial = 0) => {
    const [active, setActive] = useState<number | undefined>();
    const listRef = useRef<HTMLDivElement | null>(null);
    // a scroll fires a mouse move under a still cursor
    const mouse = useRef({ x: 0, y: 0 });
    const index = Math.max(0, Math.min(active ?? initial, count - 1));
    useEffect(() => { listRef.current?.querySelector<HTMLElement>('[data-active="true"]')?.scrollIntoView({ block: 'nearest' }); }, [index]);
    const onKeyDown = (ev: React.KeyboardEvent) => {
        if (ev.key === 'ArrowDown') { setActive(Math.min(index + 1, count - 1)); ev.preventDefault(); }
        else if (ev.key === 'ArrowUp') { setActive(Math.max(index - 1, 0)); ev.preventDefault(); }
    };
    const onMouseMove = (i: number) => (ev: React.MouseEvent) => {
        if (ev.clientX === mouse.current.x && ev.clientY === mouse.current.y) return;
        mouse.current = { x: ev.clientX, y: ev.clientY };
        setActive(i);
    };
    const rowProps = (i: number) => ({ 'data-active': i === index, onMouseMove: onMouseMove(i) });
    return { index, reset: () => setActive(undefined), listRef, onKeyDown, rowProps };
};

type NavRow = { key: string, content: JSX.Element, onPick: () => void, group?: string, color?: string, title?: string };

const navRowStyles = (active: boolean, border?: string) => ({ root: { padding: '3px 8px', cursor: 'pointer', borderRadius: 4, borderLeft: border, backgroundColor: active ? activeRowColor : undefined, selectors: { ':hover': { backgroundColor: activeRowColor } } } });

// search box over highlighted rows, Enter picks, a divider between groups
const NavListCallout: React.FC<{ target: React.RefObject<HTMLDivElement | null>, width: number, placeholder: string, search: string, onSearchChange: (text: string) => void, rows: NavRow[], initial?: number, bordered?: boolean, emptyText?: string, preventDismissOnEvent?: ICalloutProps['preventDismissOnEvent'], onDismiss: () => void }> =
    ({ target, width, placeholder, search, onSearchChange, rows, initial, bordered, emptyText, preventDismissOnEvent, onDismiss }) => {
    const nav = useListNavigation(rows.length, initial);
    const theme = getHordeTheme();
    return <Callout target={target} onDismiss={onDismiss} preventDismissOnEvent={preventDismissOnEvent} setInitialFocus={false} isBeakVisible={false} directionalHint={DirectionalHint.bottomLeftEdge}>
        <Stack tokens={{ childrenGap: 6 }} style={{ margin: '10px 12px', width }}>
            <SearchBox autoFocus placeholder={placeholder} value={search} styles={{ root: { height: 28 } }}
                onChange={(_, v) => { onSearchChange(v ?? ""); nav.reset(); }} onEscape={onDismiss} onSearch={() => rows[nav.index]?.onPick()} onKeyDown={nav.onKeyDown} />
            <div ref={nav.listRef} style={{ maxHeight: 320, overflowY: 'auto' }}>
                {rows.map((row, i) => <Fragment key={row.key}>
                    {i > 0 && row.group !== rows[i - 1].group && <div style={{ borderTop: `1px solid ${theme.palette.neutralQuaternary}`, margin: '4px 0' }} />}
                    <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} styles={navRowStyles(nav.index === i, bordered ? teamColorBorder(row.color) : undefined)} {...nav.rowProps(i)} title={row.title} onClick={row.onPick}>
                        {row.content}
                    </Stack>
                </Fragment>)}
                {!rows.length && !!emptyText && <Text variant="small" style={{ color: theme.palette.neutralTertiary, padding: 6 }}>{emptyText}</Text>}
            </div>
        </Stack>
    </Callout>;
};

export type TeamPick = { kind: 'registered', team: TestTeamProxy } | { kind: 'loose', text: string } | { kind: 'none' };

// audit value, empty clears the team
export const teamPickValue = (pick: TeamPick) => pick.kind === 'registered' ? pick.team.name : pick.kind === 'loose' ? pick.text : "";

export const TeamPicker: React.FC<{ value?: string, looseValues: string[], looseColor?: (text: string) => string | undefined, onChange: (pick: TeamPick) => void, disabled?: boolean, width?: number }> = observer(({ value, looseValues, looseColor, onChange, disabled, width }) => {
    testTeamHandler.subscribeToIndexUpdate();

    const [isOpen, setIsOpen] = useState(false);
    const [search, setSearch] = useState("");
    const buttonRef = useRef<HTMLDivElement | null>(null);
    const theme = getHordeTheme();

    const resolved = testTeamHandler.resolve(value);
    const label = resolved?.name ?? value;
    const color = resolved?.color || (value ? looseColor?.(value) : undefined);

    const lower = search.trim().toLowerCase();
    const matches = (text?: string) => !lower || (!!text && text.toLowerCase().includes(lower));

    const registered = testTeamHandler.all.filter(t => matches(t.name) || matches(t.category) || !!t.aliases?.some(a => matches(a)));
    // loose texts resolving to a team are listed as that team
    const loose = Array.from(new Map(looseValues.filter(v => !testTeamHandler.resolve(v)).map(v => [v.toLowerCase(), v])).values())
        .sort((a, b) => a.localeCompare(b)).filter(v => matches(v));
    const typed = search.trim();
    const typedKey = teamKey(typed);
    const canUseTyped = typedKey.length > 0 && !testTeamHandler.resolve(typed) && !loose.some(v => teamKey(v) === typedKey);
    // listed while a team is set
    const noneVisible = !!value && matches("No team");

    const close = () => { setIsOpen(false); setSearch(""); };
    const pick = (p: TeamPick) => { onChange(p); close(); };

    // rows in display order
    const rows: NavRow[] = [
        ...(noneVisible ? [{ key: 'none', group: 'none', color: getStatusColors().get(StatusColor.Warnings), title: "clear the team", onPick: () => pick({ kind: 'none' }),
            content: <Text style={{ ...ellipsis, color: theme.palette.neutralTertiary }}>No team</Text> }] : []),
        ...registered.map(team => ({ key: `team_${team.id}`, group: 'registered', color: team.color, onPick: () => pick({ kind: 'registered', team }),
            content: <>
                <Text style={ellipsis} title={team.name}>{team.name}</Text>
                <Stack grow />
                {!!team.category && <Text variant="small" style={{ color: theme.palette.neutralTertiary, whiteSpace: 'nowrap' }}>{team.category}</Text>}
            </> })),
        ...loose.map(text => ({ key: `loose_${text}`, group: 'loose', color: looseColor?.(text), title: "not registered", onPick: () => pick({ kind: 'loose', text }),
            content: <Text style={ellipsis}>{text}</Text> })),
        ...(canUseTyped ? [{ key: 'typed', group: 'loose', onPick: () => pick({ kind: 'loose', text: typed }),
            content: <><FontIcon iconName="Add" style={{ fontSize: 11 }} /><Text style={ellipsis}>Use '{typed}'</Text></> }] : []),
    ];

    // inside the anchor, the layer span would take a Stack gap otherwise
    return <div ref={buttonRef} style={{ display: 'inline-block' }}>
            <DefaultButton disabled={disabled} title={label} text={label || "Team"} onClick={() => setIsOpen(v => !v)}
                onRenderText={() => <Stack horizontal verticalAlign="center" style={{ width: '100%', minWidth: 0 }}>
                    <span style={{ ...ellipsis, flexGrow: 1, textAlign: 'left', fontWeight: 400, opacity: label ? 1 : 0.6 }}>{label || "Team"}</span>
                    <FontIcon iconName="ChevronDown" style={{ fontSize: 10, paddingLeft: 6 }} />
                </Stack>}
                styles={{ root: { width: width ?? 170, height: 24, minWidth: 0, padding: '0 8px', borderLeft: teamColorBorder(color) }, label: { margin: 0, minWidth: 0, width: '100%' } }} />
        {isOpen &&
            <NavListCallout target={buttonRef} width={280} placeholder="Search teams..." search={search} onSearchChange={setSearch} rows={rows} bordered emptyText="No match"
                initial={Math.max(0, rows.findIndex(row => row.group !== 'none'))} preventDismissOnEvent={isInsideNestedFluentPopup} onDismiss={close} />
        }
        </div>;
});

enum TeamUserType {
    Owner = "Owner",
    Member = "Member",
}

const userTagStyle = { backgroundColor: booleanColors.get(false), padding: '2px 9px', borderRadius: 11, height: 23 };

const byTestName = (a: TestNameRef, b: TestNameRef) => a.name.localeCompare(b.name);

// live: ran in the selected period, meta: what sets same-name tests apart, hint: why the test is dimmed
type TestInfo = { live: boolean, meta?: string, hint?: string };

// tests of every visible stream plus the display info, built once per cache key
type TestCatalog = { tests: TestNameRef[], info: (ref: TestNameRef) => TestInfo, elsewhere: (ref: TestNameRef) => string | undefined };
const buildTestCatalog = (handler: TestDataHandler): TestCatalog => {
    const { tests, streamsOf } = indexStreamTests(handler.testStreams.values());
    const nameOf = (id: string) => projectStore.streamById(id)?.fullname ?? id;
    const elsewhere = otherStreamsHints(streamsOf, handler.stream, nameOf);
    const hintOf = (ref: TestNameRef, live: boolean) => elsewhere(ref) ?? (live ? undefined : "No run in the selected period");
    const status = handler.selectedStatusStream;
    if (!status) return { tests, elsewhere, info: ref => ({ live: false, hint: hintOf(ref, false) }) };
    const metaMask = new SameNameMetaMask();
    status.tests.forEach((metaStatus, test) => metaMask.add(test, Array.from(metaStatus.sessions.keys())));
    return {
        tests, elsewhere, info: ref => {
            const metaStatus = status.tests.get(ref);
            return { live: !!metaStatus, meta: metaMask.describe(ref, metaStatus?.sessions.keys().find(m => !!m)), hint: hintOf(ref, !!metaStatus) };
        }
    };
};

// stands in for the metadata of a stale test, UE.BootTest(Titan) gives Titan
const keySuffix = (ref: TestNameRef) => /\(([^()]+)\)\s*$/.exec(ref.key)?.[1];

// same as the Summary and Health lists
const renderTestName = (ref: TestNameRef, info: TestInfo, dim?: boolean, struck?: boolean, noTitle?: boolean) => {
    const suffix = info.meta ?? keySuffix(ref);
    return <Text style={{ ...ellipsis, maxWidth: 260, opacity: dim ? 0.6 : 1, textDecoration: struck ? 'line-through' : undefined, color: info.live ? undefined : getHordeTheme().palette.neutralTertiary }} title={noTitle ? undefined : info.hint ? `${ref.key}\n${info.hint}` : ref.key}>
        {ref.name}{!!suffix && <span style={{ fontSize: 11 }}> - {suffix}</span>}
    </Text>;
};

// Enter or click picks, the popup stays open for the next one
const TestSearchCallout: React.FC<{
    tests: TestNameRef[], exclude: Set<string>, elsewhere: (ref: TestNameRef) => string | undefined, displayInfo: (ref: TestNameRef) => TestInfo,
    target: React.RefObject<HTMLDivElement | null>, onPick: (ref: TestNameRef) => void, onDismiss: () => void
}> = observer(({ tests, exclude, elsewhere, displayInfo, target, onPick, onDismiss }) => {
    testTeamHandler.subscribeToIndexUpdate();

    const [search, setSearch] = useState("");
    const theme = getHordeTheme();

    const query = parseSearch(search);
    const scored = query ? tests.flatMap(ref => {
        const rank = exclude.has(ref.id) ? undefined : rankSearch(ref, query);
        return rank === undefined ? [] : [{ ref, rank, here: !elsewhere(ref), tags: matchedTags(ref, query).map(t => `#${t}`) }];
    }).sort((a, b) => a.rank - b.rank || Number(b.here) - Number(a.here) || byTestName(a.ref, b.ref)).slice(0, 20) : [];
    const teamText = (ref: TestNameRef) => ref.team ? (testTeamHandler.resolve(ref.team)?.name ?? ref.team) : undefined;
    const rows: NavRow[] = scored.map(({ ref, tags }) => {
        const current = teamText(ref);
        return { key: `add_${ref.id}`, title: ref.key, onPick: () => onPick(ref), content: <>
            <FontIcon iconName="Add" style={{ fontSize: 11 }} />
            {renderTestName(ref, displayInfo(ref))}
            {!!tags.length && <Text variant="small" style={{ ...ellipsis, maxWidth: 140, color: theme.palette.neutralTertiary }} title={tags.join(" ")}>{tags.join(" ")}</Text>}
            <Stack grow />
            {!!current && <Text variant="small" style={{ ...ellipsis, maxWidth: 120, color: theme.palette.neutralTertiary }} title={`moves from ${current}`}>{current}</Text>}
        </> };
    });

    return <NavListCallout target={target} width={360} placeholder="Search tests, #tag..." search={search} onSearchChange={setSearch} rows={rows} emptyText={query ? "No match" : undefined}
        onDismiss={() => { setSearch(""); onDismiss(); }} />;
});

// staged in the item's transaction, the dialog's commit posts them
const TeamTests: React.FC<{ item: TestTeamItem, canEdit: boolean, committing: boolean }> = observer(({ item, canEdit, committing }) => {
    const handler = item.handler;
    handler?.subscribeToFilter();
    testTeamHandler.subscribeToIndexUpdate();
    item.subscribeUpdate();

    const [searchOpen, setSearchOpen] = useState(false);
    const addRef = useRef<HTMLDivElement | null>(null);
    const failureColor = getStatusColors().get(StatusColor.Failure);
    // rebuilt when the stream data settles, a mid-query build is redone
    const infoKey = `${handler?.filterUpdated}`;
    const loading = handler?.queryLoading ?? false;
    const infoCache = useRef<{ key: string, partial: boolean, catalog: TestCatalog }>();
    const cached = infoCache.current;
    if (handler && (!cached || (!loading && (cached.key !== infoKey || cached.partial)))) infoCache.current = { key: infoKey, partial: loading, catalog: buildTestCatalog(handler) };
    const catalog = infoCache.current?.catalog;

    if (!handler || !handler.stream || !catalog) return null;
    const displayInfo = catalog.info;

    const staged = item.stagedTests;
    // staged edits are dimmed, leaves also struck through
    const members = catalog.tests.filter(ref => item.isMember(ref) || staged.has(ref)).sort(byTestName);
    const exclude = new Set(members.map(ref => ref.id));

    const renderTag = (ref: TestNameRef) => {
        // true joins, false leaves, undefined is an untouched member
        const edit = staged.get(ref);
        const leaving = edit === false;
        const error = item.testErrors.get(ref);
        const info = displayInfo(ref);
        return <TestNameHoverCard key={`test-${ref.id}`} test={ref} handler={handler} hint={info.hint}><Stack style={userTagStyle} horizontal verticalAlign="center">
            {renderTestName(ref, info, edit !== undefined, leaving, true)}
            {!!error && !committing && <FontIcon iconName="ErrorBadge" title={`${error} Commit again to retry.`} style={{ fontSize: 13, paddingLeft: 6, color: failureColor }} />}
            {committing && edit !== undefined
                ? <Spinner size={SpinnerSize.xSmall} style={{ paddingLeft: 6 }} />
                : canEdit && <FontIcon iconName={leaving ? "Undo" : "Cancel"} title={edit === undefined ? "remove" : "undo"} style={{ cursor: 'pointer', fontSize: 11, paddingLeft: 6 }} onClick={() => item.stageTest(ref, leaving)} />}
        </Stack></TestNameHoverCard>;
    };

    // five rows of tags before it scrolls
    const tagsMaxHeight = 5 * 23 + 4 * 6;

    return <Stack tokens={{ childrenGap: 6 }}>
        <Label>Tests</Label>
        <div>
            <div style={{ display: 'flex', flexWrap: 'wrap', alignItems: 'center', gap: 6, maxHeight: tagsMaxHeight, overflowX: 'hidden', overflowY: 'auto' }}>
                {members.map(renderTag)}
                {canEdit &&
                    <div ref={addRef}>
                        <Stack style={{ ...userTagStyle, width: 46 }} horizontal verticalAlign="center" horizontalAlign="center">
                            <FontIcon iconName="AddTo" style={{ cursor: 'pointer', fontSize: 15, padding: 2 }} title="add a test" onClick={() => setSearchOpen(v => !v)} />
                        </Stack>
                    </div>
                }
            </div>
            {/* outside the scroll box, the layer placeholder span must not land in it */}
            {searchOpen && canEdit &&
                <TestSearchCallout tests={catalog.tests} exclude={exclude} elsewhere={catalog.elsewhere} displayInfo={displayInfo} target={addRef} onPick={ref => item.stageTest(ref, true)} onDismiss={() => setSearchOpen(false)} />
            }
        </div>
    </Stack>;
});

const onRenderAliasItem = (props: IPickerItemProps<ITag>) => {
    const item = props.item;
    return <Stack style={{ marginTop: 2, marginLeft: 3 }} key={`alias_item_${item.key}`}>
                <PrimaryButton
                    iconProps={{ iconName: "Cancel", styles: { root: { fontSize: 12, margin: 0, padding: 0 } } }}
                    styles={{ label: { ...ellipsis, minWidth: 0, maxWidth: 150, margin: 0, paddingLeft: 3 } }}
                    style={{ padding: 2, paddingLeft: 5, paddingRight: 5, fontSize: 12, height: "unset" }}
                    text={item.name}
                    title={item.name}
                    onClick={props.onRemoveItem} />
            </Stack>;
};

// onRegistered fires when a draft registers, the dialog stays open
export const TestTeamDetailsModal: React.FC<{ item: TestTeamItem, onDismiss: () => void, onRegistered?: (team: TestTeamProxy) => void }> = observer(({ item, onDismiss, onRegistered }) => {
    const [isCalloutVisible, setCalloutVisible] = useState(false);
    const [isCommitting, setCommitting] = useState(false);
    const [confirmUnregister, setConfirmUnregister] = useState(false);
    const [userPicker, setUserPicker] = useState<TeamUserType | undefined>();
    const [colorPickerOpen, setColorPickerOpen] = useState(false);
    const [, setUsersTick] = useState(0);
    const [usersFailed, setUsersFailed] = useState(false);
    const colorRef = useRef<HTMLDivElement | null>(null);

    item.subscribeUpdate();
    testTeamHandler.subscribeToIndexUpdate();

    const { hordeClasses } = getHordeStyling();
    const theme = getHordeTheme();

    const readOnly = !item.isDraft && !testTeamHandler.canManage(item.proxy);
    const canEdit = !readOnly && !isCommitting;

    const userKey = [...(item.owners ?? []), ...(item.members ?? [])].join(",");
    useEffect(() => {
        const userIds = userKey ? userKey.split(",") : [];
        if (userIds.length) {
            usersInfoCache.fetchUsersInfo(userIds)
                .then(fetched => { if (fetched.length) setUsersTick(t => t + 1); })
                .catch(reason => { console.debug(`Failed to fetch team users: ${reason}`); setUsersFailed(true); });
        }
    }, [userKey]);

    const title = item.isDraft ? "New Team" : `Team - ${item.proxy!.name}`;

    // a registered draft stays open for test drafting
    const commit = async (thenClose?: boolean) => {
        const wasDraft = item.isDraft;
        setCommitting(true);
        const result = await item.commitTransaction();
        setCommitting(false);
        // the team registers even when a test post fails
        if (wasDraft && item.proxy) {
            onRegistered?.(item.proxy);
        }
        if (thenClose) {
            setCalloutVisible(false);
            if (result && !item.isTransient) onDismiss();
        }
    };

    const unregister = async () => {
        setConfirmUnregister(false);
        setCommitting(true);
        const result = await testTeamHandler.unregister(item.proxy!);
        setCommitting(false);
        if (result) {
            item.discardTransaction();
            onDismiss();
        } else {
            item.lastError = item.proxy!.lastError;
            item.setUpdated();
        }
    };

    const sameUser = (a: string, b: string) => a.toLowerCase() === b.toLowerCase();

    const refuse = (message: string) => {
        item.lastError = message;
        item.setUpdated();
    };

    // one list per user, the draft creator is already an owner
    const refusalFor = (type: TeamUserType, userId: string): string | undefined => {
        const isCreator = item.isDraft && sameUser(userId, dashboard.userId);
        const isOwner = isCreator || !!item.owners?.some(u => sameUser(u, userId));
        const isMember = !!item.members?.some(u => sameUser(u, userId));
        if (type === TeamUserType.Owner) {
            if (isMember) return "Already a member, remove them from the members first.";
            if (isCreator) return "You already own the team as its creator.";
            if (isOwner) return "Already an owner.";
        } else {
            if (isCreator) return "You own the team as its creator.";
            if (isOwner) return "Already an owner, remove them from the owners first.";
            if (isMember) return "Already a member.";
        }
        return undefined;
    };

    const addUser = (type: TeamUserType, userId: string) => {
        const refused = refusalFor(type, userId);
        if (refused) {
            return refuse(refused);
        }
        if (type === TeamUserType.Owner) {
            item.owners = [...(item.owners ?? []), userId];
        } else {
            item.members = [...(item.members ?? []), userId];
        }
    };

    const removeUser = (type: TeamUserType, userId: string) => {
        if (type === TeamUserType.Owner) {
            item.owners = item.owners?.filter(u => !sameUser(u, userId));
        } else {
            item.members = item.members?.filter(u => !sameUser(u, userId));
        }
    };

    const renderUsers = (label: string, type: TeamUserType, users?: string[]) => {
        const isOwners = type === TeamUserType.Owner;
        // the server adds the creator as owner
        const creator = isOwners && item.isDraft && !users?.some(u => sameUser(u, dashboard.userId)) ? dashboard.userId : undefined;
        return <Stack tokens={{ childrenGap: 6 }} styles={{ root: { flex: '1 1 0', minWidth: 0 } }}>
            <Label style={{ whiteSpace: 'nowrap' }}>{label}</Label>
            <Stack horizontal tokens={{ childrenGap: 6 }} wrap verticalAlign="center">
                {!!creator &&
                    <Stack key={`${type}-${creator}`} style={userTagStyle} horizontal verticalAlign="center" title={`${dashboard.email} - the creator owns the team`}>
                        <Text style={{ whiteSpace: 'nowrap' }}>{dashboard.username}</Text>
                    </Stack>
                }
                {users?.map(user => {
                    // the server would keep the previous owners on an empty list
                    const last = isOwners && !item.isDraft && users.length === 1;
                    return <Stack key={`${type}-${user}`} style={userTagStyle} horizontal verticalAlign="center" title={usersInfoCache.getInfo(user)?.email ?? user}>
                        <Text style={{ whiteSpace: 'nowrap' }}>{usersInfoCache.getInfo(user)?.name ?? (usersFailed ? user : <Spinner size={SpinnerSize.xSmall} />)}</Text>
                        {canEdit &&
                            <FontIcon iconName="Cancel" title={last ? "a team keeps at least one owner" : "remove"}
                                style={{ cursor: last ? 'not-allowed' : 'pointer', fontSize: 11, paddingLeft: 6, opacity: last ? 0.4 : 1 }}
                                onClick={last ? undefined : () => removeUser(type, user)} />
                        }
                    </Stack>;
                })}
                {!users?.length && isOwners && !creator && <Text variant="small" style={{ color: theme.palette.neutralTertiary }}>none</Text>}
                {canEdit &&
                    <Stack style={{ ...userTagStyle, width: 46 }} horizontal verticalAlign="center" horizontalAlign="center">
                        <FontIcon iconName="AddTo" style={{ cursor: 'pointer', fontSize: 15, padding: 2 }} title={`add ${isOwners ? "an owner" : "a member"}`} onClick={() => setUserPicker(type)} />
                    </Stack>
                }
            </Stack>
        </Stack>;
    };

    const aliasTags: ITag[] = (item.aliases ?? []).map(a => ({ key: teamKey(a), name: a }));
    // the typed text is the suggestion
    const resolveAlias = (filter: string, selected?: ITag[]): ITag[] => {
        const text = filter.trim();
        const key = teamKey(text);
        if (!key || key === teamKey(item.name) || selected?.some(t => t.key === key)) {
            return [];
        }
        return [{ key, name: text }];
    };

    const categoryOptions: IComboBoxOption[] = testTeamHandler.categories.map(c => ({ key: c.toLowerCase(), text: c }));

    return <Modal isOpen={true} isBlocking={true} className={hordeClasses.modal} styles={{ main: { padding: 4, width: 640 } }} onDismiss={() => { if (item.isTransient) { setCalloutVisible(true) } else { onDismiss(); } }}>
            {!!userPicker &&
                <UserPickerModal
                    validate={(userId) => refusalFor(userPicker, userId)}
                    onSelect={(userId?: string) => { if (userId) addUser(userPicker, userId); }}
                    onClose={() => setUserPicker(undefined)}
                />
            }
            {confirmUnregister &&
                <ConfirmationDialog isOpen={true} title={`Unregister team ${item.proxy?.name}?`}
                    subText={`Tests keep their team text.${item.isTransient ? " Unsaved changes are discarded." : ""}`}
                    confirmText="Unregister" cancelText="Cancel"
                    onConfirm={() => { unregister(); }} onCancel={() => setConfirmUnregister(false)} />
            }
            <Stack grow>
                <Stack horizontal verticalAlign="center">
                    <Stack verticalAlign="center" style={{ marginLeft: 8, paddingLeft: 8, minWidth: 0, borderLeft: teamColorBorder(item.color) }}>
                        <Text style={{ ...ellipsis, fontSize: 16, fontWeight: 600 }} title={title}>{title}</Text>
                    </Stack>
                    <Stack grow />
                    {item.isTransient &&
                        <Stack style={{ paddingRight: 6 }} title={item.canCommit ? "Commit changes" : "A name is required"}>
                            {!isCommitting &&
                                <IconButton
                                    iconProps={{ iconName: 'Save', style: { fontSize: 16 } }}
                                    ariaLabel="Commit changes"
                                    disabled={!item.canCommit}
                                    onClick={() => commit()}
                                />
                            }
                            {isCommitting &&
                                <Spinner style={{ width: 32 }} size={SpinnerSize.small} />
                            }
                        </Stack>
                    }
                    {!isCommitting && item.isTransient &&
                        <Stack style={{ paddingRight: 6 }} title="Discard changes">
                            <IconButton
                                iconProps={{ iconName: 'History', style: { fontSize: 14 } }}
                                ariaLabel="Revert changes"
                                onClick={() => item.discardTransaction()}
                            />
                        </Stack>
                    }
                    <Stack className="TeamClose">
                        <IconButton
                            iconProps={{ iconName: 'Cancel' }}
                            ariaLabel="Close popup modal"
                            onClick={() => { if (item.isTransient) { setCalloutVisible(true) } else { onDismiss(); } }}
                        />
                        {isCalloutVisible &&
                            <FocusTrapCallout
                                target=".TeamClose"
                                style={{ padding: '20px 24px', width: 300 }}
                                isBeakVisible
                                onDismiss={() => setCalloutVisible(false)}
                            >
                                {!isCommitting &&
                                    <Stack tokens={{ childrenGap: 6 }}>
                                        <Text block>You have uncommitted changes to this team.</Text>
                                        <Text block>Do you want to commit them?</Text>
                                        <FocusZone handleTabKey={FocusZoneTabbableElements.all} isCircularNavigation>
                                            <Stack horizontal horizontalAlign="center" verticalAlign="center">
                                                <PrimaryButton
                                                    iconProps={{ iconName: 'Save', style: { fontSize: 16 } }}
                                                    disabled={!item.canCommit}
                                                    onClick={() => commit(true)}
                                                >Commit</PrimaryButton>
                                                <DefaultButton
                                                    iconProps={{ iconName: 'History', style: { fontSize: 14 } }}
                                                    onClick={() => { item.discardTransaction(); setCalloutVisible(false); onDismiss(); }}
                                                >Discard</DefaultButton>
                                                <DefaultButton
                                                    onClick={() => { setCalloutVisible(false); }}
                                                >Cancel</DefaultButton>
                                            </Stack>
                                        </FocusZone>
                                    </Stack>
                                }
                                {isCommitting &&
                                    <Stack horizontal>
                                        <Text block>Committing changes...</Text>
                                        <Spinner style={{ width: 32 }} size={SpinnerSize.small} />
                                    </Stack>
                                }
                            </FocusTrapCallout>
                        }
                    </Stack>
                </Stack>
                <Stack tokens={{ childrenGap: 14 }} style={{ padding: '8px 12px 12px 12px' }}>
                    {!!item.lastError && <MessageBar messageBarType={MessageBarType.error} isMultiline={false}>{item.lastError}</MessageBar>}
                    {readOnly && <MessageBar messageBarType={MessageBarType.info} isMultiline={false}>View only, owners can edit.</MessageBar>}
                    <Stack horizontal tokens={{ childrenGap: 16 }} verticalAlign="start">
                        <TextField label="Name" required disabled={!canEdit} value={item.name} placeholder="team name" styles={{ root: { width: 320 } }}
                            onChange={(_, value) => item.name = value ?? ""}
                            onBlur={() => { const trimmed = item.name.trim(); if (trimmed !== item.name) item.name = trimmed; }} />
                        <ComboBox key={`category-${item.category ?? ""}`} label="Category" disabled={!canEdit} allowFreeform autoComplete="on" placeholder="none"
                            options={categoryOptions} text={item.category ?? ""} styles={{ root: { width: 200 } }}
                            onChange={(_1, option, _3, value) => { const text = option?.text ?? value; item.category = categoryOptions.find(o => o.key === text?.toLowerCase())?.text ?? text; }} />
                        <Stack>
                            <Label>Color</Label>
                            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }}>
                                <div ref={colorRef}>
                                    <DefaultButton disabled={!canEdit} title={item.color ?? "no color"} onClick={() => { if (!item.color) item.color = randomTeamColor(); setColorPickerOpen(v => !v); }}
                                        onRenderText={() => item.color ? null : <FontIcon iconName="Color" style={{ fontSize: 16 }} />} text=" "
                                        styles={{ root: { minWidth: 0, width: 32, height: 32, padding: 0, borderRadius: 8, backgroundColor: item.color, border: item.color ? 'none' : undefined } }} />
                                    {colorPickerOpen &&
                                        <Callout target={colorRef} onDismiss={() => setColorPickerOpen(false)} setInitialFocus={false} isBeakVisible={false} directionalHint={DirectionalHint.bottomLeftEdge}>
                                            <Stack className="horde-no-darktheme" style={{ padding: 8 }}>
                                                <ColorPicker color={item.color ?? "#808080"} alphaType="none" showPreview={true}
                                                    onChange={(_, color: IColor) => item.color = `#${color.hex}`}
                                                    styles={{ panel: { padding: 8 }, root: { maxWidth: 300, minWidth: 300 }, colorRectangle: { height: 200 } }} />
                                            </Stack>
                                        </Callout>
                                    }
                                </div>
                                {!!item.color && canEdit && <Link onClick={() => item.color = undefined}>Clear</Link>}
                            </Stack>
                        </Stack>
                    </Stack>
                    {item.isRenamed && <MessageBar messageBarType={MessageBarType.info} isMultiline={false}>The previous name is kept as an alias so the tests keep resolving.</MessageBar>}
                    <Stack tokens={{ childrenGap: 5 }}>
                        <Label>Aliases</Label>
                        <TagPicker disabled={!canEdit} selectedItems={aliasTags}
                            styles={{ input: { height: 28 }, itemsWrapper: { marginRight: 3, marginBottom: 2 } }}
                            inputProps={{ placeholder: aliasTags.length ? undefined : "other names resolving to the team" }}
                            pickerSuggestionsProps={{ noResultsFoundText: "type an alias" }}
                            onRenderItem={onRenderAliasItem}
                            removeButtonAriaLabel="Remove"
                            selectionAriaLabel="Aliases"
                            onResolveSuggestions={resolveAlias}
                            getTextFromItem={(tag) => tag.name}
                            onChange={(tags) => item.aliases = tags?.map(t => t.name)} />
                    </Stack>
                    <Stack horizontal tokens={{ childrenGap: 16 }} verticalAlign="start">
                        {renderUsers("Owners", TeamUserType.Owner, item.owners)}
                        {renderUsers("Members", TeamUserType.Member, item.members)}
                    </Stack>
                    <TeamTests item={item} canEdit={canEdit} committing={isCommitting} />
                    <Stack horizontal verticalAlign="center" style={{ paddingTop: 4 }}>
                        {!item.isDraft && canEdit &&
                            <DefaultButton text="Unregister" disabled={isCommitting} onClick={() => setConfirmUnregister(true)}
                                styles={{
                                    root: { backgroundColor: withAlpha(theme.palette.red, "33"), borderColor: withAlpha(theme.palette.red, "BF"), color: withAlpha(theme.palette.red, "BF") },
                                    rootHovered: { backgroundColor: withAlpha(theme.palette.red, "4D"), borderColor: theme.palette.red, color: theme.palette.red },
                                    rootPressed: { backgroundColor: withAlpha(theme.palette.red, "66"), borderColor: theme.palette.redDark, color: theme.palette.redDark }
                                }} />
                        }
                        <Stack grow />
                        {!item.isDraft &&
                            <Link href={`/test-automation/team/${item.id}`} target="_blank" title="open team history">
                                <FontIcon iconName="TimeEntry" style={{ cursor: 'pointer', fontSize: 17, padding: 2 }} />
                            </Link>
                        }
                    </Stack>
                </Stack>
            </Stack>
        </Modal>;
});
