// Copyright Epic Games, Inc. All Rights Reserved.

import { Spinner, SpinnerSize, Stack } from "@fluentui/react"
import { getJobSummaries, JobSummary } from "./api";
import { makeObservable, observable } from "mobx";
import { observer } from "mobx-react-lite";
import React, { useEffect } from "react";
import { getHordeStyling } from "horde/styles/Styles";
import { CSVTable, IColumnProvider, IDataProvider } from "./CSVComponent";
import { useWindowSize } from "horde/base/utilities/hooks";
import { Breadcrumbs } from "horde/components/Breadcrumbs";
import { TopNav } from "horde/components/TopNav";
import { Text } from '@fluentui/react';

// #region -- Data Handler --

class AnalyticsHandler implements IDataProvider, IColumnProvider {

    constructor() {
        makeObservable(this);
        this.columns = [];
        this.data = [];
    }

    // #region -- IColumnProvider --

    @observable
    columns: string[] = [];

    // #endregion -- IColumnProvider --

    // #region -- IDataProvider --

    @observable
    data: JobSummary[] = [];

    // #endregion -- IDataProvider --

    async query() {
        this.querying = true;

        try {
            this.jobSummaryData = await getJobSummaries();
        } catch (errorReason) {
            console.log(errorReason);
        }

        this.querying = false;
        this.data = this.jobSummaryData;
        this.columns = this.jobSummaryData.length >= 1 ? Object.keys(this.jobSummaryData[0]) : [];
    }

    // #region -- Local Members --

    @observable
    querying: boolean;

    jobSummaryData: JobSummary[] = [];

    // #endregion -- Local Members --
}

// #endregion --  Data Handler --

// #region -- Visual Components --

/**
 * Analytics prototyping view.
 * @returns React component.
 */
export const AnalyticsView: React.FC = observer(() => {
    useEffect(() => {
        handler.query();
    }, []);

    const { hordeClasses, modeColors } = getHordeStyling();
    const windowSize = useWindowSize();

    return (
        <Stack className={hordeClasses.horde}>
            <TopNav />
            <Breadcrumbs items={[{ text: 'Analytics Sandbox' }]} />
            <Stack horizontal>
                <div key={`windowsize_automationview_${windowSize.width}_${windowSize.height}`} style={{ width: 0, flexShrink: 0, backgroundColor: modeColors.background }} />
                <Stack horizontalAlign="center" grow styles={{ root: { width: "100%", padding: 12, backgroundColor: modeColors.background } }}>
                    <Stack styles={{ root: { width: "100%" } }}>
                        <Stack horizontal styles={{ root: { minHeight: '85vh' } }} >
                            <Stack id="parent-analytics-trends" styles={{
                                root: {
                                    overflowX: "auto",
                                    overflowY: "visible",
                                    minWidth: 0,
                                    position: "relative",
                                    border: `${modeColors.content} solid 2px`
                                }
                            }}>
                                {handler.querying ? (
                                    <Spinner style={{ paddingTop: 16 }} size={SpinnerSize.large} />
                                ) : handler.data.length === 0 ? (
                                    <Text
                                        variant="medium"
                                        styles={{ root: { paddingTop: 16, color: modeColors.textSecondary } }}
                                    >
                                        No data available for the selected filters.
                                    </Text>
                                ) : (
                                    <CSVTable dataProvider={handler} columnProvider={handler} />
                                )}
                            </Stack>
                        </Stack>
                    </Stack>
                </Stack>
            </Stack>
        </Stack>
    )
});

// #endregion -- Visual Components --

let handler: AnalyticsHandler = new AnalyticsHandler();