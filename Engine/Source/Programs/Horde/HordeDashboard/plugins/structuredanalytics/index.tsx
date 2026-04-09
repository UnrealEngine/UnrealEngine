// Copyright Epic Games, Inc. All Rights Reserved.

import { MountType, registerHordePlugin } from "hordePlugins";
import { AnalyticsView } from "./AnalyticsView";
registerHordePlugin({
    id: "structuredanalytics",
    routes: [
        { path: "structuredanalytics", element: <AnalyticsView /> },
    ],
    mounts: [
        {
            type: MountType.TopNav,
            context: "Tools",
            text: "Analytics - Structured Analytics",
            route: "/structuredanalytics"
        }
    ]
});