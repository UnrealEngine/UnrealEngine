// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { autorun } from "mobx";
import dashboard, { Dashboard } from "horde/backend/Dashboard";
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

describe("Dashboard.showOthersPreflights", () => {

    // A loaded user whose Show All Preflights preference is on or off.
    const userData = (showPreflights: boolean) => ({
        id: "test-user", name: "Test", claims: [], pinnedJobIds: [],
        dashboardSettings: { preferences: new Map([[DashboardPreference.ShowPreflights, showPreflights ? "true" : "false"]]) }
    });

    // Tests run under node, which has no sessionStorage; this stands in for one browser session.
    const stubSessionStorage = () => {
        const items = new Map<string, string>();
        vi.stubGlobal("sessionStorage", {
            getItem: (key: string) => items.get(key) ?? null,
            setItem: (key: string, value: string) => { items.set(key, value); },
            removeItem: (key: string) => { items.delete(key); }
        });
        return items;
    };

    // A second store sharing the stubbed sessionStorage is what a page reload produces.
    const reloadedDashboard = (showPreflights: boolean) => {
        const reloaded = new Dashboard();
        (reloaded as any).data = userData(showPreflights);
        return reloaded;
    };

    let originalData: unknown;
    beforeEach(() => {
        originalData = (dashboard as any).data;
        vi.mocked(backend.updateUser).mockClear();
    });
    afterEach(() => {
        // The store is a module singleton; drop the session choice and the fake user so neither leaks into the next test.
        dashboard.setShowOthersPreflights(undefined);
        (dashboard as any).data = originalData;
        vi.unstubAllGlobals();
        expect(dashboard.available).toBe(false);
    });

    it("defaults to the preference when no choice was made this session", () => {
        (dashboard as any).data = userData(true);
        expect(dashboard.showOthersPreflights).toBe(true);

        (dashboard as any).data = userData(false);
        expect(dashboard.showOthersPreflights).toBe(false);
    });

    it("a session choice wins over the preference in both directions", () => {
        (dashboard as any).data = userData(true);
        dashboard.setShowOthersPreflights(false);
        expect(dashboard.showOthersPreflights).toBe(false);

        (dashboard as any).data = userData(false);
        dashboard.setShowOthersPreflights(true);
        expect(dashboard.showOthersPreflights).toBe(true);
    });

    it("a session choice does not change the saved preference", () => {
        (dashboard as any).data = userData(true);

        dashboard.setShowOthersPreflights(false);

        expect(dashboard.showPreflights).toBe(true);
        expect(backend.updateUser).not.toHaveBeenCalled();
    });

    it("a session choice survives a reload", () => {
        stubSessionStorage();
        (dashboard as any).data = userData(true);

        dashboard.setShowOthersPreflights(false);

        expect(reloadedDashboard(true).showOthersPreflights).toBe(false);
    });

    it("setting the preference replaces the session choice", () => {
        const items = stubSessionStorage();
        (dashboard as any).data = userData(false);
        dashboard.setShowOthersPreflights(false);

        dashboard.setShowPreflights(true);

        expect(dashboard.showOthersPreflights).toBe(true);
        // Nothing is left in storage, so a reload follows the preference as well.
        expect(items.size).toBe(0);
        expect(reloadedDashboard(true).showOthersPreflights).toBe(true);
    });

    it("setting the preference to its current value still replaces the session choice", () => {
        // setPreference returns early when the value is unchanged; the session choice must be dropped regardless.
        (dashboard as any).data = userData(true);
        dashboard.setShowOthersPreflights(false);

        dashboard.setShowPreflights(true);

        expect(dashboard.showOthersPreflights).toBe(true);
    });

    it("keeps the choice in memory when sessionStorage is unavailable", () => {
        vi.stubGlobal("sessionStorage", {
            getItem: () => { throw new Error("blocked"); },
            setItem: () => { throw new Error("blocked"); },
            removeItem: () => { throw new Error("blocked"); }
        });
        (dashboard as any).data = userData(true);

        expect(() => dashboard.setShowOthersPreflights(false)).not.toThrow();
        expect(dashboard.showOthersPreflights).toBe(false);
        expect(reloadedDashboard(true).showOthersPreflights).toBe(true);
    });

    it("notifies observers when the session choice changes", () => {
        // The stream view is a MobX observer that does not subscribe to the update counter, so the choice itself must be observable.
        (dashboard as any).data = userData(false);
        const seen: boolean[] = [];
        const dispose = autorun(() => { seen.push(dashboard.showOthersPreflights); });

        dashboard.setShowOthersPreflights(true);
        dashboard.setShowOthersPreflights(undefined);
        dispose();

        expect(seen).toEqual([false, true, false]);
    });
});