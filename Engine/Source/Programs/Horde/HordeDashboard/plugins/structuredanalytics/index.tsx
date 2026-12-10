// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { MountType, registerHordePlugin } from "hordePlugins";
import { DatabaseInsightsView } from "./views/DatabaseInsightsView";
import { PendingUpdatesView } from "./views/PendingUpdatesView";
import { SchemaAuthorView } from "./views/SchemaAuthorView";
import { SchemaDetailView } from "./views/SchemaDetailView";
import { SchemaListView } from "./views/SchemaListView";

// Single TopNav entry. The Schemas list page is the hub: it links to New Schema,
// Pending Updates, and per-event detail views via in-page buttons. The Database
// Insights view is linked from the server status page's Database panel instead.
registerHordePlugin({
    id: "structuredanalytics",
    routes: [
        { path: "structuredanalytics/schemas", element: <SchemaListView /> },
        { path: "structuredanalytics/schemas/new", element: <SchemaAuthorView /> },
        { path: "structuredanalytics/schemas/pending", element: <PendingUpdatesView /> },
        { path: "structuredanalytics/schemas/:eventName", element: <SchemaDetailView /> },
        { path: "structuredanalytics/database", element: <DatabaseInsightsView /> }
    ],
    mount: {
        type: MountType.TopNav,
        context: "Tools",
        text: "Analytics - Schemas",
        route: "/structuredanalytics/schemas"
    }
});
