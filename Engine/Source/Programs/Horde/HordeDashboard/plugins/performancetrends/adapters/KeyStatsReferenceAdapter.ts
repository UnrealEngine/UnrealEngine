// Copyright Epic Games, Inc. All Rights Reserved.

import { PerformanceBudgetResponse } from "../api";
import { KeyStatsData } from "../metrictypes/KeyStatsData";
import { PerformanceTrendContext } from "../metrictypes/PerformanceTrendsTypes";
import { MetricReferencePoint, ReferenceThresholds } from "../viewgenerators/PerformanceTrendRenderTypes";

/**
 * Adapter interface for converting external data sources to strongly-typed reference points.
 */
export interface IReferencePointAdapter<T extends PerformanceTrendContext> {
    /**
     * Converts a budget response to a typed reference point.
     * @param budget The budget response from the API.
     * @returns A strongly-typed reference point.
     */
    fromBudget(budget: PerformanceBudgetResponse): MetricReferencePoint<T>;
}

/**
 * Adapter for converting PerformanceBudgetResponse to MetricReferencePoint<KeyStatsData>.
 * Maps budget thresholds to strongly-typed KeyStatsData properties.
 */
export class KeyStatsReferenceAdapter implements IReferencePointAdapter<KeyStatsData> {
    /**
     * Converts a budget response to a typed reference point for KeyStatsData.
     * @param budget The budget response from the API.
     * @returns A strongly-typed reference point with thresholds.
     */
    fromBudget(budget: PerformanceBudgetResponse): MetricReferencePoint<KeyStatsData> {
        const thresholds: ReferenceThresholds<KeyStatsData> = {};

        // Map each threshold to the strongly-typed property
        for (const threshold of budget.thresholds) {
            const propKey = threshold.metricName as keyof ReferenceThresholds<KeyStatsData>;
            thresholds[propKey] = {
                thresholdValue: threshold.thresholdValue,
                largerIsWorse: threshold.largerIsWorse,
                name: propKey
            };
        }

        return {
            id: `budget:${budget.id}`,
            label: `Budget: ${budget.name}`,
            thresholds
        };
    }
}

/**
 * Singleton instance of the KeyStatsReferenceAdapter.
 */
export const keyStatsReferenceAdapter = new KeyStatsReferenceAdapter();
