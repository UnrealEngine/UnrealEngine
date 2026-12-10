// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { IContextualMenuItem } from '@fluentui/react';

export const NO_OTHER_STREAM_TEXT = 'No other stream with results for this test available';

// An empty ContextualMenu renders nothing, so show a disabled hint instead
export const streamMenuItems = (items: IContextualMenuItem[], selectable: number, text: string): IContextualMenuItem[] => {
    return selectable > 0 ? items : [{ key: 'no_other_stream', text, disabled: true }];
};
