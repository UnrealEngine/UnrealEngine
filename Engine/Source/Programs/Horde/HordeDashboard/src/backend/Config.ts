// Copyright Epic Games, Inc. All Rights Reserved.

import backend from '.';

export type SiteConfig = {
    environment: "dev" | "production" | "dev-local" | "";
    plugins?: string[];
    datadogClient?: string;
}

export function getSiteConfig(): SiteConfig {

	const serverEnvironment = backend.serverInfo?.environment;
	const isDev = serverEnvironment === "Development";

	return {
		"environment": isDev ? "dev" : "production",
		"datadogClient" : "",
		"plugins": [
			"AutomatedTestSession",
			"UnrealAutomatedTests",
			"SimpleTestReport"
		]
	};
}
