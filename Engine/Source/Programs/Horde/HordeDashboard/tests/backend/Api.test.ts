// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { describe, expect, it } from "vitest";
import { DashboardPreference } from "horde/backend/Api";

describe("DashboardPreference", () => {
    it("DashboardPreference carries ShowHolidayEvents so it is persisted and read back", () => {
        expect(DashboardPreference.ShowHolidayEvents).toBe("ShowHolidayEvents");
        expect(Object.keys(DashboardPreference)).toContain("ShowHolidayEvents");
    });
});
