// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { ActionButton, Checkbox, ComboBox, DefaultButton, DetailsList, DetailsListLayoutMode, Dialog, DialogFooter, DialogType, IColumn, IComboBoxOption, IconButton, Label, MessageBar, MessageBarType, Modal, mergeStyles, PrimaryButton, SearchBox, SelectionMode, Spinner, SpinnerSize, Stack, Text, TextField } from "@fluentui/react";
import { observer } from "mobx-react-lite";
import React, { useEffect, useRef, useState } from "react";
import backend from "../../backend";
import { AccountClaimMessage, CreateServiceAccountRequest, GetAccountEntitlementsResponse, GetAccountScopeEntitlementsResponse, GetServiceAccountResponse, UpdateServiceAccountRequest } from "../../backend/Api";
import { PollBase } from "../../backend/PollBase";
import { copyToClipboardAsync } from "../../base/utilities/clipboard";
import { useWindowSize } from "../../base/utilities/hooks";
import { getHordeStyling } from "../../styles/Styles";
import { getHordeTheme } from "../../styles/theme";
import { Breadcrumbs } from "../Breadcrumbs";
import { TopNav } from "../TopNav";
import { errorDialogStore } from "../error/ErrorStore";
import moment from "moment";

class ServiceAccountHandler extends PollBase {

   constructor(pollTime = 60000) {

      super(pollTime);

   }

   clear() {
      this.loaded = false;
      this.accounts = [];
      this.accountGroups = [];
      super.stop();
   }

   async poll(): Promise<void> {

      try {

         // Groups are served by the user account api, which the caller may not have access to. They
         // are only a shortcut for editing group claims, so failing to get them isn't fatal here.
         const [accounts, accountGroups] = await Promise.all([
            backend.getServiceAccounts(),
            backend.getAccountGroups().catch(() => [] as AccountClaimMessage[])
         ]);

         // Ordering is applied by the view, which sorts on the selected column
         this.accounts = accounts;
         this.accountGroups = accountGroups;
         this.loaded = true;
         this.setUpdated();

      } catch (err) {
         console.error(err);
      }

   }

   loaded = false;

   accounts: GetServiceAccountResponse[] = [];
   accountGroups: AccountClaimMessage[] = [];
}

const handler = new ServiceAccountHandler();

// Claim values are much more readable than the fully qualified claim types, which are shown on hover
const claimSummary = (account: GetServiceAccountResponse) => (account.claims ?? []).map(c => c.value).join(", ");

// Everything in a row that the search box looks at, including the claim types which are only visible on hover
const searchText = (account: GetServiceAccountResponse) => [
   account.id,
   account.name ?? "",
   account.enabled ? "Enabled" : "Disabled",
   account.description ?? "",
   ...(account.claims ?? []).flatMap(claim => [claim.type, claim.value])
].join("\n").toLowerCase();

// The row actions are only shown for the row being pointed at, or tabbed into, so that they don't
// repeat down every row of the table. Keying the second case off focus-visible rather than focus
// keeps a clicked button from holding its row open after the pointer has moved away.
const rowActionsClass = mergeStyles({
   opacity: 0,
   selectors: {
      ".ms-DetailsRow:hover &": { opacity: 1 },
      "&:has(:focus-visible)": { opacity: 1 }
   }
});

// Marks each occurrence of the search text in place, so a match can be spotted within the row that contains it
const highlightText = (text: string, search: string, color: string): React.ReactNode => {

   if (!search.length || !text.length) {
      return text;
   }

   const lower = text.toLowerCase();
   const parts: React.ReactNode[] = [];

   for (let index = 0; ;) {
      const found = lower.indexOf(search, index);
      if (found === -1) {
         parts.push(text.substring(index));
         break;
      }
      parts.push(text.substring(index, found));
      parts.push(<span key={`match_${found}`} style={{ backgroundColor: color }}>{text.substring(found, found + search.length)}</span>);
      index = found + search.length;
   }

   return <>{parts}</>;
}

// Shown once after a token is created or reset, as the server never returns it again
const NewTokenDialog: React.FC<{ token: string, onClose: () => void }> = ({ token, onClose }) => {

   const [copied, setCopied] = useState(false);
   const theme = getHordeTheme();

   const onCopy = async () => {
      if (await copyToClipboardAsync(token)) {
         setCopied(true);
         window.setTimeout(() => setCopied(false), 1500);
      }
   };

   return <Dialog
      hidden={false}
      onDismiss={onClose}
      minWidth={560}
      dialogContentProps={{
         type: DialogType.normal,
         title: `New Service Token`,
         subText: `A new service token has been generated. Copy it now, it can't be retrieved later.`
      }}
      modalProps={{ isBlocking: true, topOffsetFixed: true, styles: { main: { padding: 8, width: 560, hasBeenOpened: false, top: "120px", position: "absolute" } } }} >
      <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 8 }}
         style={{ padding: 8, border: `1px solid ${theme.semanticColors.inputBorder}`, backgroundColor: theme.semanticColors.disabledBackground }}>
         <Stack grow style={{ minWidth: 0 }}>
            <Text style={{ fontFamily: "Horde Cousine Regular", wordBreak: "break-all", userSelect: "all" }}>{token}</Text>
         </Stack>
         <IconButton iconProps={{ iconName: copied ? "CheckMark" : "Copy" }} title={copied ? "Copied" : "Copy to clipboard"} ariaLabel="Copy token to clipboard" onClick={() => onCopy()} />
      </Stack>
      <DialogFooter>
         <PrimaryButton onClick={onClose} text="Ok" />
      </DialogFooter>
   </Dialog>
}

// Shows the actions an account can perform in each acl scope, as resolved from its claims by the server
const EntitlementsModal: React.FC<{ account: GetServiceAccountResponse, onClose: () => void }> = ({ account, onClose }) => {

   const { hordeClasses } = getHordeStyling();
   const [entitlements, setEntitlements] = useState<GetAccountEntitlementsResponse | undefined>(undefined);
   const [error, setError] = useState("");
   const [filter, setFilter] = useState("");
   const [sort, setSort] = useState<{ key: string, descending: boolean }>({ key: "column_scope", descending: false });

   useEffect(() => {
      let cancelled = false;
      backend.getServiceAccountEntitlements(account.id).then(response => {
         if (!cancelled) {
            setEntitlements(response);
         }
      }).catch(reason => {
         console.error(reason);
         if (!cancelled) {
            setError(`${reason}`);
         }
      });
      return () => { cancelled = true };
   }, [account.id]);

   const allScopes = entitlements?.scopes ?? [];

   // Matching on a scope keeps all of its actions, matching on an action narrows the row to
   // the actions that matched
   const search = filter.trim().toLowerCase();
   const items: GetAccountScopeEntitlementsResponse[] = allScopes.map(scope => {
      const actions = [...scope.actions].sort();
      if (!search.length || scope.name.toLowerCase().indexOf(search) !== -1) {
         return { name: scope.name, actions: actions };
      }
      const matched = actions.filter(action => action.toLowerCase().indexOf(search) !== -1);
      return matched.length ? { name: scope.name, actions: matched } : undefined;
   }).filter((scope): scope is GetAccountScopeEntitlementsResponse => !!scope);

   const sortKey = (scope: GetAccountScopeEntitlementsResponse) => sort.key === "column_actions" ? scope.actions.join(", ") : scope.name;
   items.sort((a, b) => (sort.descending ? -1 : 1) * sortKey(a).localeCompare(sortKey(b)) || a.name.localeCompare(b.name));

   const columns: IColumn[] = [
      { key: 'column_scope', name: 'Scope', minWidth: 300, maxWidth: 300, isResizable: false, isMultiline: true },
      { key: 'column_actions', name: 'Actions', minWidth: 380, isResizable: false, isMultiline: true },
   ].map(column => {
      return { ...column, isSorted: sort.key === column.key, isSortedDescending: sort.key === column.key && sort.descending, onColumnClick: (ev, clicked) => setSort({ key: clicked.key, descending: sort.key === clicked.key ? !sort.descending : false }) };
   });

   const renderItem = (item: GetAccountScopeEntitlementsResponse, index?: number, column?: IColumn) => {
      if (column?.key === "column_scope") {
         return <Text style={{ wordBreak: "break-all", fontFamily: "Horde Open Sans SemiBold" }}>{item.name}</Text>
      }
      if (column?.key === "column_actions") {
         return <Text style={{ whiteSpace: "normal", wordBreak: "break-word" }}>{item.actions.join(", ")}</Text>
      }
      return null;
   };

   // Blocking, so escape and clicking outside leave it open. The Ok button closes it.
   return <Modal className={hordeClasses.modal} isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 800, hasBeenOpened: false, top: "120px", position: "absolute" } }} >
      <Stack style={{ padding: 8 }}>
         <Stack style={{ paddingBottom: 16 }}>
            <Text variant="mediumPlus" style={{ fontFamily: "Horde Open Sans SemiBold" }}>{`Entitlements: ${account.name}`}</Text>
         </Stack>

         {!!error && <MessageBar messageBarType={MessageBarType.error} isMultiline={true}>{error}</MessageBar>}

         {!error && !entitlements && <Stack verticalAlign="center" style={{ padding: 32 }}>
            <Spinner size={SpinnerSize.large} />
         </Stack>}

         {!!entitlements && <Stack tokens={{ childrenGap: 12 }}>
            {entitlements.administrator && <MessageBar messageBarType={MessageBarType.warning} isMultiline={false}>This account has administrator access.</MessageBar>}

            {!allScopes.length && <Text style={{ opacity: 0.6 }}>This account isn't entitled to any actions.</Text>}

            {!!allScopes.length && <Stack tokens={{ childrenGap: 8 }}>
               <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 12 }}>
                  <Stack grow>
                     <SearchBox placeholder="Filter scopes or actions" value={filter} onChange={(ev, value) => setFilter(value ?? "")} onClear={() => setFilter("")} />
                  </Stack>
                  <Text style={{ opacity: 0.6 }}>{search.length ? `${items.length} of ${allScopes.length} scopes` : `${allScopes.length} scopes`}</Text>
               </Stack>

               {!items.length && <Text style={{ opacity: 0.6 }}>No scopes or actions match the filter.</Text>}

               {!!items.length && <div style={{ maxHeight: "50vh", overflowY: "auto" }}>
                  <DetailsList
                     items={items}
                     columns={columns}
                     selectionMode={SelectionMode.none}
                     layoutMode={DetailsListLayoutMode.justified}
                     compact={true}
                     onRenderItemColumn={renderItem}
                  />
               </div>}
            </Stack>}
         </Stack>}

         <Stack horizontal style={{ paddingTop: 32 }}>
            <Stack grow />
            <PrimaryButton onClick={onClose} text="Ok" />
         </Stack>
      </Stack>
   </Modal>
}

const AccountPanel: React.FC = observer(() => {

   const [state, setState] = useState<{ showEditor?: boolean, editAccount?: GetServiceAccountResponse }>({});
   const [entitlementsAccount, setEntitlementsAccount] = useState<GetServiceAccountResponse | undefined>(undefined);
   const [newToken, setNewToken] = useState("");
   const [sort, setSort] = useState<{ key: string, descending: boolean }>({ key: "column_name", descending: false });
   const [filter, setFilter] = useState("");
   const theme = getHordeTheme();

   const search = filter.trim().toLowerCase();
   const highlightColor = `${theme.palette.themePrimary}40`;
   const highlight = (text: string) => highlightText(text, search, highlightColor);

   // subscribe
   if (handler.updated) { };

   // Sort key for each column, the returned values are compared as strings
   const sortKeys: Record<string, (account: GetServiceAccountResponse) => string> = {
      column_name: account => account.name ?? "",
      column_status: account => account.enabled ? "0" : "1",
      column_description: account => account.description ?? "",
      column_claims: account => claimSummary(account),
   };

   const onColumnClick = (column: IColumn) => {
      setSort({ key: column.key, descending: sort.key === column.key ? !sort.descending : false });
   };

   // The id isn't a column of its own, it's on the name's hover title and in the editor, which keeps
   // the table down to the fields that are actually scanned
   const columns: IColumn[] = [
      { key: 'column_name', name: 'Name', minWidth: 220, maxWidth: 220, isResizable: false },
      { key: 'column_status', name: 'Status', minWidth: 72, maxWidth: 72, isResizable: false },
      { key: 'column_description', name: 'Description', minWidth: 380, maxWidth: 380, isResizable: false },
      { key: 'column_claims', name: 'Claims', minWidth: 300, isResizable: false },
      { key: 'column_actions', name: 'Actions', minWidth: 72, maxWidth: 72, isResizable: false, onRenderHeader: () => null },
   ].map(column => {
      if (!sortKeys[column.key]) {
         return column;
      }
      return { ...column, isSorted: sort.key === column.key, isSortedDescending: sort.key === column.key && sort.descending, onColumnClick: (ev, clicked) => onColumnClick(clicked) };
   });

   const sortKey = sortKeys[sort.key] ?? sortKeys["column_name"];
   const matching = search.length ? handler.accounts.filter(account => searchText(account).indexOf(search) !== -1) : handler.accounts;
   const accounts = [...matching].sort((a, b) => {
      // Disabled accounts group together at the bottom, unless status is the column being sorted on
      if (sort.key !== "column_status" && a.enabled !== b.enabled) {
         return a.enabled ? -1 : 1;
      }
      return ((sort.descending ? -1 : 1) * sortKey(a).localeCompare(sortKey(b))) || (a.name ?? "").localeCompare(b.name ?? "");
   });

   const renderItem = (item: GetServiceAccountResponse, index?: number, column?: IColumn) => {
      if (!column) {
         return null;
      }

      // Disabled accounts are greyed out. This is set on the elements themselves, as the theme colors
      // the details row and would otherwise win.
      const style = item.enabled ? undefined : { color: theme.semanticColors.disabledText };

      if (column.name === "Name") {
         // The id has no column of its own, so it's here on hover and selectable in the editor
         return <Stack><Text style={style} title={`${item.name ?? ""} (${item.id})`}>{highlight(item.name ?? "")}</Text></Stack>
      }

      if (column.name === "Status") {

         return <Stack>
            <Text style={style}>{highlight(item.enabled ? "Enabled" : "Disabled")}</Text>
         </Stack>
      }

      if (column.name === "Description") {

         return <Stack><Text style={style}>{highlight(item.description ?? "")}</Text></Stack>
      }

      if (column.name === "Claims") {

         if (!item.claims?.length) {
            return <Stack><Text style={{ ...style, opacity: 0.6 }}>None</Text></Stack>
         }

         // Values alone are readable at a glance, each one shows its full claim type on hover
         return <Text nowrap style={style}>
            {item.claims.map((claim, claimIndex) => <span key={`claim_${claimIndex}`} title={`${claim.type} = ${claim.value}`}>
               {claimIndex > 0 ? ", " : ""}{highlight(claim.value)}
            </span>)}
         </Text>
      }

      if (column.name === "Actions") {

         // Both actions share a single column, side by side, and only appear on the row being used
         const buttonStyles = { root: { height: 24, width: 24 } };
         // Clicking leaves focus on the button, which would keep the row's actions up after the pointer
         // moves on, so a clicked button gives focus back
         const onAction = (target: unknown, action: () => void) => {
            if (target instanceof HTMLElement) {
               target.blur();
            }
            action();
         };
         return <Stack horizontal horizontalAlign="end" verticalAlign="center" className={rowActionsClass}>
            <IconButton styles={buttonStyles} iconProps={{ iconName: "Permissions" }} title="Entitlements" ariaLabel={`Entitlements for ${item.name}`} onClick={ev => onAction(ev.currentTarget, () => setEntitlementsAccount(item))} />
            <IconButton styles={buttonStyles} iconProps={{ iconName: "Edit" }} title="Edit" ariaLabel={`Edit ${item.name}`} onClick={ev => onAction(ev.currentTarget, () => setState({ showEditor: true, editAccount: item }))} />
         </Stack>
      }

      return null;
   };

   const { hordeClasses } = getHordeStyling();

   return (<Stack>
      {!!newToken && <NewTokenDialog token={newToken} onClose={() => setNewToken("")} />}
      {!!entitlementsAccount && <EntitlementsModal account={entitlementsAccount} onClose={() => setEntitlementsAccount(undefined)} />}
      {!!state.showEditor && <ServiceAccountEditor accountIn={state.editAccount} onClose={(newToken?: string) => {
         setState({})
         if (newToken?.length) {
            setNewToken(newToken);
         }
      }} />}
      <Stack style={{paddingBottom: 12}}>
         <Stack verticalAlign="center">
            <Stack horizontal verticalAlign="center" tokens={{ childrenGap: 12 }}>
               {/* Rows that don't match are hidden. The search covers everything in a row, including the
                   claim types, which are only shown on hover. */}
               <Stack style={{ width: 320 }}>
                  <SearchBox placeholder="Search accounts" value={filter} onChange={(ev, value) => setFilter(value ?? "")} onClear={() => setFilter("")} />
               </Stack>
               {!!search.length && <Text style={{ opacity: 0.6 }}>{`${accounts.length} of ${handler.accounts.length} accounts`}</Text>}
               <Stack grow />
               <PrimaryButton styles={{ root: { fontFamily: "Horde Open Sans SemiBold" } }} onClick={() => setState({ showEditor: true, editAccount: undefined })}>Create Account</PrimaryButton>
            </Stack>
            {!accounts.length && handler.loaded && <Stack horizontalAlign="center">
               <Text variant="mediumPlus">{search.length ? "No Matching Service Accounts" : "No Service Accounts Found"}</Text>
            </Stack>}
         </Stack>
      </Stack>

      {!!accounts.length && <Stack className={hordeClasses.raised} >
         <Stack styles={{ root: { paddingLeft: 12, paddingRight: 12, paddingBottom: 12, width: "100%" } }} >
            <Stack>
               <DetailsList
                  items={accounts}
                  columns={columns}
                  selectionMode={SelectionMode.none}
                  layoutMode={DetailsListLayoutMode.justified}
                  compact={true}
                  onRenderItemColumn={renderItem}
               />
            </Stack>
         </Stack>
      </Stack>}
   </Stack>);
});


export const ServiceAccountsView: React.FC = () => {

   useEffect(() => {

      handler.start();

      return () => {
         handler.clear();
      };

   }, []);

   const windowSize = useWindowSize();
   const vw = Math.max(document.documentElement.clientWidth, window.innerWidth || 0);
   const centerAlign = vw / 2 - 720;

   const { hordeClasses, modeColors } = getHordeStyling();

   const key = `windowsize_view_${windowSize.width}_${windowSize.height}`;

   return <Stack className={hordeClasses.horde}>
      <TopNav />
      <Breadcrumbs items={[{ text: 'Service Accounts' }]} />
      <Stack styles={{ root: { width: "100%", backgroundColor: modeColors.background } }}>
         <Stack style={{ width: "100%", backgroundColor: modeColors.background }}>
            <Stack style={{ position: "relative", width: "100%", height: 'calc(100vh - 148px)' }}>
               <div style={{ overflowX: "auto", overflowY: "visible" }}>
                  <Stack horizontal style={{ paddingTop: 30, paddingBottom: 48 }}>
                     <Stack key={`${key}`} style={{ paddingLeft: centerAlign }} />
                     <Stack style={{ width: 1440 }}>
                        <AccountPanel />
                     </Stack>
                  </Stack>
               </div>
            </Stack>
         </Stack>
      </Stack>
   </Stack>
};

// A claim being edited, keyed so that rows stay stable while their type or value is empty
type ClaimEntry = {
   key: string;
   type: string;
   value: string;
}

// Editable properties of a service account, claims are tracked separately
type AccountProperties = {
   name: string;
   description: string;
   enabled: boolean;
}

const ServiceAccountEditor: React.FC<{ accountIn?: GetServiceAccountResponse, onClose: (newToken?: string) => void }> = ({ accountIn, onClose }) => {

   const [submitting, setSubmitting] = useState(false);
   const [confirmDelete, setConfirmDelete] = useState(false);
   const { hordeClasses } = getHordeStyling();
   const theme = getHordeTheme();
   const [error, setError] = useState("");
   const [account, setAccount] = useState<AccountProperties>({ name: accountIn?.name ?? "", description: accountIn?.description ?? "", enabled: accountIn?.enabled ?? true });
   const [claims, setClaims] = useState<ClaimEntry[]>(() => (accountIn?.claims ?? []).map((c, index) => ({ key: `claim_${index}`, type: c.type, value: c.value })));
   const [resetToken, setResetToken] = useState(false);

   // Unique keys for claim rows, so that editing a row doesn't remount the whole list
   const nextClaimKey = useRef(accountIn?.claims?.length ?? 0);
   const newClaimKey = () => `claim_new_${nextClaimKey.current++}`;

   const setClaim = (key: string, update: Partial<ClaimEntry>) => setClaims(current => current.map(c => c.key === key ? { ...c, ...update } : c));
   const removeClaim = (key: string) => setClaims(current => current.filter(c => c.key !== key));
   const addClaim = () => setClaims(current => [...current, { key: newClaimKey(), type: "", value: "" }]);

   // Claim types already in use on this server. These are suggestions only, any type can be entered.
   const claimTypeOptions: IComboBoxOption[] = Array.from(new Set([
      ...handler.accounts.flatMap(a => (a.claims ?? []).map(c => c.type)),
      ...handler.accountGroups.map(g => g.type),
      ...claims.map(c => c.type)
   ].filter(type => !!type.trim().length))).sort().map(type => { return { key: type, text: type } });

   // Values the server config defines for a claim type. Only groups are reported, so any other type
   // is free-form.
   const valueOptions = (type: string): IComboBoxOption[] => handler.accountGroups
      .filter(g => g.type.toLowerCase() === type.trim().toLowerCase())
      .map(g => { return { key: g.value, text: g.value } });

   const onValidate = () => {

      if (!account.name.trim().length) {
         return "Please enter a name";
      }

      if (!account.description.trim().length) {
         return "Please enter a description";
      }

      const seen = new Set<string>();
      for (const claim of claims) {
         const type = claim.type.trim();
         const value = claim.value.trim();

         if (!type.length || !value.length) {
            return "Please enter a type and value for each claim, or remove it";
         }

         const key = `${type.toLowerCase()}\n${value}`;
         if (seen.has(key)) {
            return `Duplicate claim: ${type} = ${value}`;
         }
         seen.add(key);
      }

      return undefined;
   }

   const onSave = async () => {

      const nerror = onValidate();

      if (nerror) {
         setError(nerror);
         return;
      }

      setError("");

      try {

         let newToken: string | undefined;

         const claimMessages: AccountClaimMessage[] = claims.map(c => { return { type: c.type.trim(), value: c.value.trim() } });
         const properties = { name: account.name.trim(), description: account.description.trim(), claims: claimMessages, enabled: account.enabled };

         setSubmitting(true);
         if (accountIn?.id) {
            const uaccount: UpdateServiceAccountRequest = { ...properties, resetToken: resetToken };
            const response = await backend.updateServiceAccount(accountIn.id, uaccount);
            newToken = response?.newSecretToken;
         } else {
            const naccount: CreateServiceAccountRequest = { ...properties };
            const response = await backend.createServiceAccount(naccount)
            newToken = response?.secretToken;
         }
         setSubmitting(false);
         onClose(newToken);
         handler.poll();

      } catch (reason) {
         console.error(reason);
         errorDialogStore.set({
            reason: `${reason}`,
            title: `Service Account Modification Error`,
            message: `There was an issue modifying the service account.\n\nReason: ${reason}\n\nTime: ${moment.utc().format("MMM Do, HH:mm z")}`
         }, true);

         setSubmitting(false);
      }

   }

   const onDelete = async () => {

      try {
         setSubmitting(true);
         await backend.deleteServiceAccount(accountIn!.id);
         setSubmitting(false);
         onClose();
         handler.poll();
      } catch (reason) {
         console.error(reason);
         setSubmitting(false);
      }
   }

   if (submitting) {
      return <Modal isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 400, hasBeenOpened: false, top: "120px", position: "absolute" } }} >
         <Stack style={{ paddingTop: 32 }}>
            <Stack tokens={{ childrenGap: 24 }} styles={{ root: { padding: 8 } }}>
               <Stack horizontalAlign="center">
                  <Text variant="mediumPlus">Please wait...</Text>
               </Stack>
               <Stack verticalAlign="center" style={{ paddingBottom: 32 }}>
                  <Spinner size={SpinnerSize.large} />
               </Stack>
            </Stack>
         </Stack>
      </Modal>
   }

   if (confirmDelete) {
      return <Dialog
         hidden={false}
         onDismiss={() => setConfirmDelete(false)}
         minWidth={512}
         dialogContentProps={{
            type: DialogType.normal,
            title: `Delete Account`,
            subText: `Confirm deletion of this service account:`,
         }}
         modalProps={{ isBlocking: true, topOffsetFixed: true, styles: { main: { padding: 8, width: 480, hasBeenOpened: false, top: "120px", position: "absolute" } } }} >
         {/* Called out in its own block rather than inline in the prose above, so the account being
             deleted is unmistakable. Shows the values on the server, not any pending form edits. */}
         <Stack tokens={{ childrenGap: 2 }} style={{ padding: 8, border: `1px solid ${theme.semanticColors.inputBorder}`, backgroundColor: theme.semanticColors.disabledBackground }}>
            <Text style={{ fontFamily: "Horde Open Sans SemiBold" }}>{accountIn?.name || "Unnamed account"}</Text>
            <Text style={{ fontFamily: "Horde Cousine Regular", fontSize: 11, color: theme.semanticColors.bodySubtext, wordBreak: "break-all", userSelect: "all" }}>{accountIn?.id}</Text>
         </Stack>
         <DialogFooter>
            <PrimaryButton onClick={() => { setConfirmDelete(false); onDelete() }} text="Delete" />
            <DefaultButton onClick={() => setConfirmDelete(false)} text="Cancel" />
         </DialogFooter>
      </Dialog>
   }


   return <Modal className={hordeClasses.modal} isOpen={true} isBlocking={true} topOffsetFixed={true} styles={{ main: { padding: 8, width: 720, hasBeenOpened: false, top: "120px", position: "absolute" } }} >
      <Stack style={{ padding: 8 }}>
         <Stack style={{ paddingBottom: 16 }}>
            <Text variant="mediumPlus" style={{ fontFamily: "Horde Open Sans SemiBold" }}>{accountIn ? "Edit Service Account" : "New Service Account"}</Text>
         </Stack>
         {!!error && <Stack>
            <MessageBar key={`validation_error`} messageBarType={MessageBarType.error} isMultiline={false}>{error}</MessageBar>
         </Stack>}

         {/* The id is assigned by the server and can't be changed, but is still selectable so it can be copied */}
         {!!accountIn && <Stack style={{ padding: 8 }}>
            <TextField label="Id" readOnly={true} spellCheck={false} value={accountIn.id}
               styles={{ field: { color: theme.semanticColors.disabledText }, fieldGroup: { backgroundColor: theme.semanticColors.disabledBackground } }} />
         </Stack>}

         {/* Required fields say so in their placeholder, which is visible exactly while the field is
             still empty, rather than carrying a marker on the label */}
         <Stack style={{ padding: 8 }}>
            <TextField label="Name" autoComplete="off" spellCheck={false} placeholder="Required - name of the service account" value={account.name} onChange={(ev, value) => { setAccount({ ...account, name: value ?? "" }) }} />
         </Stack>

         <Stack style={{ padding: 8 }}>
            <TextField label="Description" autoComplete="off" spellCheck={false} placeholder="Required - description of the service" value={account.description} onChange={(ev, value) => { setAccount({ ...account, description: value ?? "" }) }} />
         </Stack>

         {/* Claims are the only access control the service account api exposes. Groups are just
             claims of the group type, so they're edited here too, with any values the server
             config defines offered as suggestions. */}
         <Stack style={{ padding: 8 }} tokens={{ childrenGap: 8 }}>
            <Label>Claims</Label>
            {!claims.length && <Text style={{ opacity: 0.6 }}>This account has no claims.</Text>}
            {claims.map((claim, index) => <Stack horizontal key={claim.key} verticalAlign="end" tokens={{ childrenGap: 8 }}>
               <Stack grow={1} style={{ minWidth: 0 }}>
                  <ComboBox label={index === 0 ? "Type" : undefined} allowFreeform autoComplete="on" useComboBoxAsMenuWidth
                     placeholder="http://epicgames.com/ue/horde/..." text={claim.type} options={claimTypeOptions}
                     onChange={(ev, option, optionIndex, value) => setClaim(claim.key, { type: (option?.key as string) ?? value ?? "" })} />
               </Stack>
               <Stack grow={1} style={{ minWidth: 0 }}>
                  {!valueOptions(claim.type).length && <TextField label={index === 0 ? "Value" : undefined} autoComplete="off" spellCheck={false} placeholder="Claim value"
                     value={claim.value} onChange={(ev, value) => setClaim(claim.key, { value: value ?? "" })} />}
                  {!!valueOptions(claim.type).length && <ComboBox label={index === 0 ? "Value" : undefined} allowFreeform autoComplete="on" useComboBoxAsMenuWidth
                     placeholder="Claim value" text={claim.value} options={valueOptions(claim.type)}
                     onChange={(ev, option, optionIndex, value) => setClaim(claim.key, { value: (option?.key as string) ?? value ?? "" })} />}
               </Stack>
               <IconButton iconProps={{ iconName: "Delete" }} title="Remove claim" ariaLabel="Remove claim" onClick={() => removeClaim(claim.key)} />
            </Stack>)}
            <Stack horizontalAlign="start">
               <ActionButton iconProps={{ iconName: "Add" }} text="Add Claim" onClick={() => addClaim()} />
            </Stack>
         </Stack>

         <Stack style={{ padding: 8 }}>
            <Checkbox label="Enabled" checked={account.enabled} onChange={(ev, value) => { setAccount({ ...account, enabled: value ? true : false }) }} />
         </Stack>

         {!!accountIn && <Stack style={{ padding: 8 }}>
            <Checkbox label="Reset Token" checked={resetToken} onChange={(ev, value) => { setResetToken(value ? true : false) }} />
         </Stack>}

         <Stack horizontal style={{ paddingTop: 32 }}>
            {!!accountIn && <PrimaryButton style={{ backgroundColor: "red", border: 0 }} onClick={() => setConfirmDelete(true)} text="Delete Account" />}
            <Stack grow />
            <Stack horizontal tokens={{ childrenGap: 28 }}>
               <PrimaryButton onClick={() => onSave()} text="Save" />
               <DefaultButton onClick={() => onClose()} text="Cancel" />
            </Stack>
         </Stack>
      </Stack>
   </Modal>

}