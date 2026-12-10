// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

export type IssueRowClick = { onCheckbox: boolean, selected: boolean, modifier: boolean };
export type IssueRowClickPlan = { openDetails: boolean, keepSelection: boolean };

export function planIssueRowClick(click: IssueRowClick): IssueRowClickPlan {
    if (click.onCheckbox) {
        return { openDetails: false, keepSelection: false };
    }
    return { openDetails: true, keepSelection: click.selected && !click.modifier };
}
