// Copyright Epic Games, Inc. All Rights Reserved.

export type IssueRowClick = { onCheckbox: boolean, selected: boolean, modifier: boolean };
export type IssueRowClickPlan = { openDetails: boolean, keepSelection: boolean };

export function planIssueRowClick(click: IssueRowClick): IssueRowClickPlan {
    if (click.onCheckbox) {
        return { openDetails: false, keepSelection: false };
    }
    return { openDetails: true, keepSelection: click.selected && !click.modifier };
}
