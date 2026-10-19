// Copyright Epic Games, Inc. All Rights Reserved.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import dashboard from "horde/backend/Dashboard";
import { DashboardPreference } from "horde/backend/Api";
import backend from "horde/backend";

// The store imports the backend singleton; stub it so no network call is made (vi.mock is hoisted above the imports).
vi.mock("horde/backend", () => ({
    default: { updateUser: vi.fn().mockResolvedValue({}) }
}));

describe("Dashboard.setShowHolidayEvents", () => {
    // The store is a module singleton; restore its data so one test's fake user cannot leak into the next.
    let originalData: unknown;
    let originalConfig: unknown;
    beforeEach(() => {
        originalData = (dashboard as any).data;
        originalConfig = (dashboard as any).config;
        // The backend mock is shared across tests; clear its call history so assertions see only this test's calls.
        vi.mocked(backend.updateUser).mockClear();
    });
    afterEach(() => {
        (dashboard as any).data = originalData;
        (dashboard as any).config = originalConfig;
        // No user is loaded by default; checking after every test catches a fake user leaking into the next one.
        expect(dashboard.available).toBe(false);
    });

    it("setShowHolidayEvents bumps the update counter", () => {
        // The store only accepts preference writes once a user is loaded.
        (dashboard as any).data = { id: "test-user", name: "Test", claims: [], pinnedJobIds: [], dashboardSettings: { preferences: new Map() } };

        const before = dashboard.updated;
        dashboard.setShowHolidayEvents(false);

        expect(dashboard.showHolidayEvents).toBe(false);
        expect(dashboard.updated).toBe(before + 1);
    });

    it("setShowHolidayEvents persists to preferences", () => {
        (dashboard as any).data = { id: "test-user", name: "Test", claims: [], pinnedJobIds: [], dashboardSettings: { preferences: new Map() } };

        dashboard.setShowHolidayEvents(false);

        expect(dashboard.getPreference(DashboardPreference.ShowHolidayEvents)).toBe("false");
    });

    it("setShowHolidayEvents saves the opt-out to the server account", () => {
        (dashboard as any).data = { id: "test-user", name: "Test", claims: [], pinnedJobIds: [], dashboardSettings: { preferences: new Map() } };

        dashboard.setShowHolidayEvents(false);

        // postPreferences calls updateUser before its first await, so no tick is needed after the setter returns.
        expect(backend.updateUser).toHaveBeenCalledTimes(1);
        expect(backend.updateUser).toHaveBeenCalledWith({
            dashboardSettings: { preferences: expect.objectContaining({ ShowHolidayEvents: "false" }) }
        });
    });

    it("getActiveHoliday tolerates a config without holidays", () => {
        // An older server sends no holidays field; the store must treat that as an empty list.
        (dashboard as any).config = {};

        expect(dashboard.holidays).toEqual([]);
        expect(() => dashboard.getActiveHoliday("?holiday=x")).not.toThrow();
        expect(dashboard.getActiveHoliday("?holiday=x")).toBeUndefined();
    });
});