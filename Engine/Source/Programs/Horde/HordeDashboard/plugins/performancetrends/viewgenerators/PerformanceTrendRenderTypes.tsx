// Copyright Epic Games, Inc. All Rights Reserved.

import { MetricSelectionHandler } from "../components/LineGraphComponent";
import { PerformanceTrendUIOptionsState } from "../filters/PerformanceTrendUIOptionsState";
import { ISummaryMetric } from "../metrictypes/PerformanceTrendsTypes";
import { PropertyMeta } from "../metrictypes/StatMetadata";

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
export interface IMetricViewGenerator<TMetric extends ISummaryMetric> {
    /**
     * Gets a list of views for a specific metric.
     * @returns A list of @see IMetricView objects that can be rendered.
     */
    getViews(metrics: TMetric[], uiState: PerformanceTrendUIOptionsState, selectionHandler?: MetricSelectionHandler<TMetric>): IMetricView[];

    /**
     * Gets a view that represents a detailed perspective when a set of metrics is selected for analysis.
     * @param metrics The metrics to provide a detailed view for.
     * @param uiState The UI options.
     * @returns A single @see IMetricDetailedView representing a detailed analysis.
     */
    getSelectedDetailView(metrics: TMetric[], uiState: PerformanceTrendUIOptionsState): IMetricDetailedView;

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