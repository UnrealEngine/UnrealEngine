// Copyright Epic Games, Inc. All Rights Reserved.

import { Dialog, DialogType, Label, PrimaryButton, Stack, TextField } from "@fluentui/react";
import backend from "horde/backend";
import { AddBuildHealthFiltersRequest, GetBuildHealthFilterResponse, UpdateBuildHealthFiltersRequest } from "horde/backend/Api";
import { useState } from "react";
import dashboard from "horde/backend/Dashboard";
import { EditableBuildHealthFilter } from "./BuildHealthFilterComponent";
import { getHordeTheme } from "horde/styles/theme";
import { getDateTimeString } from "./stepoutcome/StepOutcomeUtilities";

// #region -- Private Helpers --

function addLineNumbers(text: string): string {
    return text
        .split("\n")
        .map((line, i) => `${i + 1}: ${line}`)
        .join("\n");
}

function firstDiffLine(a: string, b: string): string {
    const aLines = a.split("\n");
    const bLines = b.split("\n");
    const max = Math.max(aLines.length, bLines.length);

    for (let i = 0; i < max; i++) {
        if (aLines[i] !== bLines[i]) {
            return [
                `First difference at line ${i + 1}:`,
                `OLD: ${aLines[i] ?? ""}`,
                `NEW: ${bLines[i] ?? ""}`
            ].join("\n");
        }
    }

    return "No differences found.";
}

// #endregion -- Private Helpers --

// #region -- Private Types --

/**
 * Datastructure for build health modal props.
 */
export type BuildHealthFilterModalProps = {
    // The filter to use for the modal.
    buildHealthFilter: EditableBuildHealthFilter | undefined;

    // The delegate to execute when the modal is dismissed.
    onDismiss?: (_ev?: React.MouseEvent<HTMLButtonElement>) => any;

    // The delegate to execute when the Build Health Filter has been saved.
    onSaveSuccess?: (savedFilter: GetBuildHealthFilterResponse) => any;

    // The delegate to execute when changes to the current Build Health Filter has been reverted.
    onRevert?: () => any;

    // The delegate to execute when the Build Health Filter has been deleted.
    onDeleteSuccess?: (oldFilterProjectId?: string) => any;
};

// #endregion -- Private Types --

// #region -- Components --

/**
 * Build Health Filter modal, that is responsible for the visualization and editing of a Build Health Filter
 * @param Props that describe the Build Health Filter to use for the modal, and all delegates to use for operations. 
 * @returns The component.
 */
export const BuildHealthFilterModal: React.FC<BuildHealthFilterModalProps> = ({ buildHealthFilter, onDismiss, onSaveSuccess, onDeleteSuccess, onRevert }) => {
    const theme = getHordeTheme();

    if (buildHealthFilter === undefined) {
        return;
    }

    const [state, setState] = useState<{ filterName: string, filterDescription?: string }>(buildHealthFilter !== null && (buildHealthFilter.filterName !== undefined || buildHealthFilter.filterDescription !== undefined) ? { filterName: buildHealthFilter.filterName, filterDescription: buildHealthFilter.filterDescription } : { filterName: "", filterDescription: undefined });
    const isNewFilter: boolean = buildHealthFilter.filterId === null;
    const isAdmin: boolean = dashboard.hordeGenericAdmin;
    const isOwner: boolean = buildHealthFilter.filterOwner !== null && buildHealthFilter.filterOwner.id == dashboard.userId;
    const isEditorOwner: boolean = isOwner || isAdmin;
    const isOldAndNewDiff: boolean = buildHealthFilter.oldHumanReadableQuery !== buildHealthFilter.newHumanReadableQuery || buildHealthFilter.filterName !== state.filterName || buildHealthFilter.filterDescription !== state.filterDescription;
    const hasHumanReadanbleOldQuery: boolean = buildHealthFilter.oldHumanReadableQuery !== null;

    // #region -- Action Handlers --

    async function Save(): Promise<GetBuildHealthFilterResponse | null> {
        if (buildHealthFilter?.filterId === null) {
            let request: AddBuildHealthFiltersRequest = { filterName: state.filterName, filterDescription: state.filterDescription, filterProject: buildHealthFilter.filterProjectId, filterQuery: buildHealthFilter.oldFilterQuery };
            let response: GetBuildHealthFilterResponse = await backend.addBuildHealthProjectFilter(request);

            return response;
        } else {
            let request: UpdateBuildHealthFiltersRequest = { filterName: state.filterName, filterDescription: state.filterDescription, filterQuery: buildHealthFilter!.newFilterQuery };
            let response: GetBuildHealthFilterResponse = await backend.updateBuildHealthProjectFilter(buildHealthFilter?.filterId!, request);
            return response;
        }
    };

    async function SaveAsCopy(): Promise<GetBuildHealthFilterResponse | null> {
        if (buildHealthFilter?.filterId === null || buildHealthFilter === undefined) {
            return null;
        }

        let request: AddBuildHealthFiltersRequest = { filterName: state.filterName, filterDescription: state.filterDescription, filterProject: buildHealthFilter.filterProjectId, filterQuery: buildHealthFilter.newFilterQuery };
        let response: GetBuildHealthFilterResponse = await backend.addBuildHealthProjectFilter(request);

        return response;
    };

    async function Delete(): Promise<boolean> {
        if (buildHealthFilter?.filterId === null || buildHealthFilter === undefined) {
            return false;
        }

        let response: boolean = await backend.deleteBuildHealthProjectFilter(buildHealthFilter?.filterId);

        return response;
    };

    // #endregion -- Action Handlers --

    // #region -- Button Delegates --

    const handleSaveClick = async () => {
        const savedFilter = await Save();
        if (savedFilter) {
            onSaveSuccess?.(savedFilter);
        }
    };

    const handleSaveAsCopyClick = async () => {
        const savedFilter = await SaveAsCopy();
        if (savedFilter) {
            onSaveSuccess?.(savedFilter);
        }
    };

    const handleDeleteClick = async (oldFilterProjectId?: string) => {
        const savedFilter = await Delete();
        if (savedFilter) {
            onDeleteSuccess?.(oldFilterProjectId);
        }
    };

    const handleRevertClick = () => {
        onRevert?.();
    }

    //#endregion -- Button Delegates --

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
            minWidth={1400}
            dialogContentProps={{
                type: DialogType.close,
                onDismiss: onDismiss,
                title: "Upload Build Health Filter Preset",
            }}>
            <TextField
                label="Project ID"
                value={buildHealthFilter.filterProjectId}
                readOnly
            />
            <TextField
                label="Filter Name"
                maxLength={250}
                value={state.filterName}
                onChange={(_, newValue) => {
                    setState({ ...state, filterName: newValue ?? "" })
                }}
            />
            <TextField
                label="Owner"
                value={buildHealthFilter.filterOwner !== null ? buildHealthFilter.filterOwner.name : dashboard.username}
                readOnly
            />
            <TextField
                label="Description"
                multiline
                rows={5}
                maxLength={500}
                value={state.filterDescription ?? ""}
                onChange={(_, newValue) => {
                    setState({ ...state, filterDescription: newValue ?? undefined })
                }}
            />
            <Stack horizontal tokens={{ childrenGap: 16 }}>
                {hasHumanReadanbleOldQuery && <Stack.Item grow>
                    <TextField
                        label="Old Query"
                        value={addLineNumbers(buildHealthFilter.oldHumanReadableQuery!)}
                        multiline
                        rows={15}
                        readOnly
                        resizable={false}
                        styles={{ root: { width: "100%" } }}
                    />
                </Stack.Item>}
                {(!hasHumanReadanbleOldQuery || isOldAndNewDiff) && <Stack.Item grow>
                    <TextField
                        label="New Query"
                        value={addLineNumbers(buildHealthFilter.newHumanReadableQuery)}
                        multiline
                        rows={15}
                        readOnly
                        resizable={false}
                        styles={{ root: { width: "100%" } }}
                    />
                </Stack.Item>}
            </Stack>
            {
                (hasHumanReadanbleOldQuery && isOldAndNewDiff) && <TextField
                    label="Differences"
                    value={firstDiffLine(buildHealthFilter.oldHumanReadableQuery!, buildHealthFilter.newHumanReadableQuery)}
                    multiline
                    rows={3}
                    readOnly
                    width={"50px"}
                    resizable={false}
                />
            }
            {!isNewFilter && (
                <Label styles={{
                    root: {
                        width: '100%',
                        textAlign: 'right',
                        fontStyle: 'italic',
                        color: theme.semanticColors.bodyBackgroundHovered,
                    }
                }}>
                    Filter Last Updated: {getDateTimeString(buildHealthFilter.lastUpdated)}
                </Label>
            )
            }

            {(isNewFilter || isEditorOwner) && <PrimaryButton disabled={(!isNewFilter && !isOldAndNewDiff)} onClick={() => { handleSaveClick(); }} text="Save" />}
            {!isNewFilter && <PrimaryButton onClick={() => { handleSaveAsCopyClick(); }} text="Save As Copy" />}
            {!isNewFilter && isOldAndNewDiff && <PrimaryButton onClick={() => { handleRevertClick(); }} text="Revert" />}
            {!isNewFilter && <PrimaryButton disabled={!isOwner && !isAdmin} onClick={() => { handleDeleteClick(buildHealthFilter?.filterProjectId); }} text="Delete" />}
        </Dialog >
    );
};

// #endregion -- Components --