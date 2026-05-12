// Copyright Epic Games, Inc. All Rights Reserved.

import { MetricSelectionHandler } from "../components/LineGraphComponent";
import { PerformanceTrendUIOptionsState } from "../filters/PerformanceTrendUIOptionsState";
import { PerformanceTrendContext } from "../metrictypes/PerformanceTrendsTypes";
import { PropertyMeta } from "../metrictypes/StatMetadata";

// #region -- Reference Point Types --

/**
 * Threshold metadata for a single metric property.
 */
export interface ThresholdMeta {
    /** The threshold value for this metric. */
    thresholdValue: number;
    /** Indicates whether a larger value is worse for this metric. */
    largerIsWorse: boolean;
    /** The name of the threshold. */
    name: string;
}

/**
 * Transforms all numeric properties of T into optional ThresholdMeta properties.
 * This provides strongly-typed direct property access (e.g., ref.thresholds.frametimeAvg)
 * with autocomplete support.
 */
export type ReferenceThresholds<T> = {
    [K in keyof T as T[K] extends number ? K : never]?: ThresholdMeta;
};

/**
 * Reference point structure passed to ViewGenerator.
 * Strongly typed to the metric type. The ViewGenerator is responsible for
 * matching thresholds to the appropriate metrics based on testType/platform.
 */
export interface MetricReferencePoint<T extends PerformanceTrendContext> {
    /** Identifier (e.g., "budget:abc123" or "reference:streamId"). */
    id: string;

    /** Display label for legend (e.g., "Budget: My Budget"). */
    label: string;

    /**
     * Strongly-typed threshold values - direct property access with autocomplete.
     * Example: referencePoint.thresholds.frametimeAvg?.thresholdValue
     * The ViewGenerator handles matching these to appropriate test types/platforms.
     */
    thresholds: ReferenceThresholds<T>;
}

// #endregion -- Reference Point Types --

/**
 * Interface that defines a render action.
 */
export interface IMetricView {
    /** Optional label for the metric */
    label?: string;

    /** 
     * React component representing the visualization of this metric.
     * @returns React component to render element.
    */
    Render: React.FC<{ width: number; height: number }>;
}

/**
 * Interface that defines a detailed render action.
 */
export interface IMetricDetailedView {
    Render: React.FC<{ width: number; height: number }>;
}

/**
 * Interface that describes a class capable of generating a view representing @see TMetric.
 */
export interface IMetricViewGenerator<TMetric extends PerformanceTrendContext> {
    /**
     * Gets a list of views for a specific metric.
     * @param metrics The metrics to visualize.
     * @param uiState The UI options.
     * @param selectionHandler Optional handler for metric selection events.
     * @param referencePoint Optional reference point containing threshold data for rendering reference lines.
     * @returns A list of @see IMetricView objects that can be rendered.
     */
    getViews(
        metrics: TMetric[],
        uiState: PerformanceTrendUIOptionsState,
        selectionHandler?: MetricSelectionHandler<TMetric>,
        referencePoint?: MetricReferencePoint<TMetric>
    ): IMetricView[];

    /**
     * Gets a view that represents a detailed perspective when a set of metrics is selected for analysis.
     * @param metrics The metrics to provide a detailed view for.
     * @param isFilteredContext Whether the metric set was filtered or
     * @param uiState The UI options.
     * @returns A single @see IMetricDetailedView representing a detailed analysis.
     */
    getSelectedDetailView(metrics: TMetric[], isFilteredContext: boolean, uiState: PerformanceTrendUIOptionsState): IMetricDetailedView;

    /**
     * Gets the viewable properties for this metric type.
     * @returns A map of property key to metadata.
     */
    getViewableProperties(): Map<string, PropertyMeta>;

    /**
     * Gets the default visible property keys.
     * @returns Array of property keys visible by default.
     */
    getDefaultVisibleProperties(): string[];
}