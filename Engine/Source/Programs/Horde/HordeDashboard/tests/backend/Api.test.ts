// Copyright Epic Games, Inc. All Rights Reserved.

import { describe, expect, it } from "vitest";
import { DashboardPreference } from "horde/backend/Api";

describe("DashboardPreference", () => {
    it("DashboardPreference carries ShowHolidayEvents so it is persisted and read back", () => {
        expect(DashboardPreference.ShowHolidayEvents).toBe("ShowHolidayEvents");
        expect(Object.keys(DashboardPreference)).toContain("ShowHolidayEvents");
    });
});
