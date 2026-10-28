// Copyright Epic Games, Inc. All Rights Reserved.

import { Callout, ColorPicker, ComboBox, DefaultButton, DirectionalHint, FocusTrapCallout, FocusZone, FocusZoneTabbableElements, FontIcon, IColor, IComboBoxOption, IconButton, IPickerItemProps, ITag, Label, Link, MessageBar, MessageBarType, Modal, PrimaryButton, SearchBox, Spinner, SpinnerSize, Stack, TagPicker, Text, TextField } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import { useEffect, useRef, useState } from "react";
import { getHordeStyling } from "horde/styles/Styles";
import { getHordeTheme } from "horde/styles/theme";
import dashboard, { StatusColor } from "horde/backend/Dashboard";
import { ConfirmationDialog } from "horde/components/ConfirmationDialog";
import { teamKey, TestTeamItem, testTeamHandler, TestTeamProxy } from "./testTeam";
import { getStatusColors, UserPickerModal } from "./testAutomationCommon";
import { booleanColors, UsersInfoCache } from "./testHealthData";

const usersInfoCache = new UsersInfoCache();

export const ellipsis = { overflow: 'hidden', textOverflow: 'ellipsis', whiteSpace: 'nowrap' } as const;

// clicks in nested Fluent popups count as inside
const isInsideNestedFluentPopup = (ev: Event): boolean => {
    const target = ev.target;
    return target instanceof Element && !!target.closest('.ms-Callout, .ms-Suggestions-container');
};

// #rrggbb with an alpha byte
export const withAlpha = (color: string, alphaHex: string) => /^#[0-9a-fA-F]{6}$/.test(color) ? `${color}${alphaHex}` : color;

// left border, faded when not selected, transparent keeps the alignment
export const teamColorBorder = (color?: string, faded?: boolean) => `4px solid ${color ? (faded ? withAlpha(color, "66") : color) : 'transparent'}`;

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
    const pickFirst = () => {
        const first: TeamPick | undefined = registered.length ? { kind: 'registered', team: registered[0] }
            : loose.length ? { kind: 'loose', text: loose[0] }
            : noneVisible ? { kind: 'none' }
            : canUseTyped ? { kind: 'loose', text: typed } : undefined;
        if (first) pick(first);
    };

    const rowStyles = (rowColor?: string) => ({ root: { padding: '3px 8px', cursor: 'pointer', borderRadius: 4, borderLeft: teamColorBorder(rowColor), selectors: { ':hover': { backgroundColor: 'rgba(128, 128, 128, 0.2)' } } } });

    // inside the anchor, the layer span would take a Stack gap otherwise
    return <div ref={buttonRef} style={{ display: 'inline-block' }}>
            <DefaultButton disabled={disabled} title={label} text={label || "Team"} onClick={() => setIsOpen(v => !v)}
                onRenderText={() => <Stack horizontal verticalAlign="center" style={{ width: '100%', minWidth: 0 }}>
                    <span style={{ ...ellipsis, flexGrow: 1, textAlign: 'left', fontWeight: 400, opacity: label ? 1 : 0.6 }}>{label || "Team"}</span>
                    <FontIcon iconName="ChevronDown" style={{ fontSize: 10, paddingLeft: 6 }} />
                </Stack>}
                styles={{ root: { width: width ?? 170, height: 24, minWidth: 0, padding: '0 8px', borderLeft: teamColorBorder(color) }, label: { margin: 0, minWidth: 0, width: '100%' } }} />
        {isOpen &&
            <Callout target={buttonRef} onDismiss={close} preventDismissOnEvent={isInsideNestedFluentPopup} setInitialFocus={false} isBeakVisible={false} directionalHint={DirectionalHint.bottomLeftEdge}>
                <Stack tokens={{ childrenGap: 6 }} style={{ margin: '10px 12px', width: 280 }}>
                    <SearchBox autoFocus placeholder="Search teams..." value={search} styles={{ root: { height: 28 } }}
                        onChange={(_, v) => setSearch(v ?? "")} onEscape={close} onSearch={pickFirst} />
                    <Stack style={{ maxHeight: 320, overflowY: 'auto' }}>
                        {noneVisible &&
                            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} styles={rowStyles(getStatusColors().get(StatusColor.Warnings))} title="clear the team" onClick={() => pick({ kind: 'none' })}>
                                <Text style={{ ...ellipsis, color: theme.palette.neutralTertiary }}>No team</Text>
                            </Stack>
                        }
                        {noneVisible && (!!registered.length || !!loose.length || canUseTyped) && <div style={{ borderTop: `1px solid ${theme.palette.neutralQuaternary}`, margin: '4px 0' }} />}
                        {registered.map(team =>
                            <Stack key={`team_${team.id}`} horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} styles={rowStyles(team.color)} onClick={() => pick({ kind: 'registered', team })}>
                                <Text style={ellipsis} title={team.name}>{team.name}</Text>
                                <Stack grow />
                                {!!team.category && <Text variant="small" style={{ color: theme.palette.neutralTertiary, whiteSpace: 'nowrap' }}>{team.category}</Text>}
                            </Stack>
                        )}
                        {!!registered.length && (!!loose.length || canUseTyped) && <div style={{ borderTop: `1px solid ${theme.palette.neutralQuaternary}`, margin: '4px 0' }} />}
                        {loose.map(text =>
                            <Stack key={`loose_${text}`} horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} styles={rowStyles(looseColor?.(text))} title="not registered" onClick={() => pick({ kind: 'loose', text })}>
                                <Text style={ellipsis}>{text}</Text>
                            </Stack>
                        )}
                        {canUseTyped &&
                            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }} styles={rowStyles()} onClick={() => pick({ kind: 'loose', text: typed })}>
                                <FontIcon iconName="Add" style={{ fontSize: 11 }} />
                                <Text style={ellipsis}>Use '{typed}'</Text>
                            </Stack>
                        }
                        {!noneVisible && !registered.length && !loose.length && !canUseTyped && <Text variant="small" style={{ color: theme.palette.neutralTertiary, padding: 6 }}>No match</Text>}
                    </Stack>
                </Stack>
            </Callout>
        }
        </div>;
});

enum TeamUserType {
    Owner = "Owner",
    Member = "Member",
}

const userTagStyle = { backgroundColor: booleanColors.get(false), padding: '2px 9px', borderRadius: 11, height: 23 };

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

// onRegistered fires when a draft registers, before the dialog closes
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
    const canEdit = !readOnly;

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

    // a draft closes on success, an update stays open
    const commit = async (thenClose?: boolean) => {
        const wasDraft = item.isDraft;
        setCommitting(true);
        const result = await item.commitTransaction();
        setCommitting(false);
        if (result && wasDraft && item.proxy) {
            onRegistered?.(item.proxy);
        }
        if (result && (thenClose || wasDraft)) {
            setCalloutVisible(false);
            onDismiss();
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
                        <TextField label="Name" required disabled={readOnly} value={item.name} placeholder="team name" styles={{ root: { width: 320 } }}
                            onChange={(_, value) => item.name = value ?? ""}
                            onBlur={() => { const trimmed = item.name.trim(); if (trimmed !== item.name) item.name = trimmed; }} />
                        <ComboBox key={`category-${item.category ?? ""}`} label="Category" disabled={readOnly} allowFreeform autoComplete="on" placeholder="none"
                            options={categoryOptions} text={item.category ?? ""} styles={{ root: { width: 200 } }}
                            onChange={(_1, option, _3, value) => { const text = option?.text ?? value; item.category = categoryOptions.find(o => o.key === text?.toLowerCase())?.text ?? text; }} />
                        <Stack>
                            <Label>Color</Label>
                            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }}>
                                <div ref={colorRef}>
                                    <DefaultButton disabled={readOnly} title={item.color ?? "no color"} onClick={() => setColorPickerOpen(v => !v)}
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
                        <TagPicker disabled={readOnly} selectedItems={aliasTags}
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
