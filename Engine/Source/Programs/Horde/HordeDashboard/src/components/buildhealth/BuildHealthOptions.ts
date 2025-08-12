// Copyright Epic Games, Inc. All Rights Reserved.

import { action, makeObservable, observable, runInAction } from "mobx";
import { JOBCOUNT_URL_PARAM_NAME, PROJECTS_URL_PARAM_NAME, STEPS_URL_PARAM_NAME, STREAMS_URL_PARAM_NAME, TemplateRefData, TEMPLATES_URL_PARAM_NAME } from "../buildhealth/BuildHealthDataTypes";
import { BuildHealthDataHandler } from "./BuildHealthDataHandler";
import { decodeStepKey, decodeTemplateKey, encodeStepKey, encodeTemplateKey } from "./BuildHealthUtilities";
import { Location } from 'react-router-dom';

// #region -- Options Utilities & Data Types --

/**
 * Data structure used to pass state from location query, to Build Health Options.
 */
type BuildHealthQueryParams = {
    projectIds: string[];
    streamIds: string[];
    templateIds: string[];
    stepNames: string[];
    jobCount?: number;
};

/**
 * Parses the Build Health options from the query params.
 * @param location Location object.
 * @returns Parsed Build Health Query Params.
 */
export function parseBuildHealthQueryParams(location: Location): BuildHealthQueryParams {
    const searchParams = new URLSearchParams(location.search);
    const getList = (key: string) => searchParams.get(key)?.split(",").filter(Boolean) ?? [];

    const projectIds = getList(PROJECTS_URL_PARAM_NAME);
    const streamIds = getList(STREAMS_URL_PARAM_NAME);
    const templateIds = getList(TEMPLATES_URL_PARAM_NAME);
    const stepNames = getList(STEPS_URL_PARAM_NAME);

    let jobCount: number | undefined;
    const jobCountRaw = searchParams.get(JOBCOUNT_URL_PARAM_NAME);

    if (jobCountRaw !== null) {
        const parsed = Number(jobCountRaw);
        if (Number.isFinite(parsed) && parsed >= 0) {
            jobCount = parsed;
        }
    }


    return { projectIds, streamIds, templateIds: templateIds, stepNames, jobCount };
}

/**
 * Processes provided Build Health Query Params for the Build Health View.
 * @param params The params to process.
 * @param options The Build Health Option controller to use to update options from the params.
 * @param handler  THe Build Health Data Handler to use to obtain data based on the params.
 */
export async function loadBuildHealthOptionsFromParams(
    params: BuildHealthQueryParams,
    options: BuildHealthOptionsController,
    handler: BuildHealthDataHandler) {
    if (params.jobCount) {
        runInAction(() => {
            options.setJobCount(params.jobCount!);
        });
    }

    // Get baseline project data first
    await handler.requestHierarchicalRefresh();

    runInAction(() => {
        options.clearProjects();
        params.projectIds.forEach(pid => {
            const project = handler.projectsData.find(p => p.id === pid);
            if (project) {
                options.toggleProject(pid, project.name, true);
            }
            else {
                console.warn(`Project parameter provided in URL query (${pid}) that could not be matched to underlying data - discarding.`);
            }
        });
    });

    await handler.getStreamData({ streams: true });

    runInAction(() => {
        options.clearStreams();
        params.streamIds.forEach(sid => {
            const stream = handler.streamsData.find(s => s.id === sid);
            if (stream) {
                options.toggleStream(sid, stream.name, true);
            }
            else {
                console.warn(`Stream parameter provided in URL query (${sid}) that could not be matched to underlying data - discarding.`);
            }
        });
    });

    await handler.getTemplateData({ jobs: true });

    runInAction(() => {
        options.clearTemplates();
        params.templateIds.forEach(tid => {
            const template = handler.templatesData.find(t => t.id === tid);
            if (template) {
                options.toggleTemplate(encodeTemplateKey(template), template.name, true);
            }
            else {
                console.warn(`Template parameter provided in URL query (${tid}) that could not be matched to underlying data - discarding.`);
            }
        });
    });

    await handler.getStepData({ steps: true });

    runInAction(() => {
        options.clearSteps();
        params.stepNames.forEach(name => {
            const step = handler.stepData.find(s => s.name.toLowerCase() === name.toLowerCase());
            if (step) {
                options.toggleStep(encodeStepKey(step), step.name, true);
            }
            else {
                console.warn(`Step name parameter provided in URL query (${name}) that could not be matched to underlying data - discarding.`);
            }
        });

        options.synchronizeDerivedKeys();
    });
}

// #endregion -- Options Utilities & Data Types --

/**
 * Build Health View Options.
 */
export class BuildHealthOptionsState {

    // #region -- Published Options --

    @observable stepOutcomeEnabledStreamKeys: string[] = [];
    @observable stepOutcomeEnabledJobKeys: string[] = [];
    @observable stepOutcomeEnabledStepKeys: string[] = [];
    @observable stepOutcomeTotalJobs: number = 25;

    // #endregion -- Published Options --

    // #region -- User Selected Options --

    @observable enabledProjects: Record<string, string> = {};
    @observable enabledStreams: Record<string, string> = {};
    @observable enabledTemplates: Record<string, string> = {};
    @observable enabledSteps: Record<string, string> = {};

    // #endregion -- User Selected Options --

    // #region -- Constructor --

    constructor() {
        makeObservable(this);
    }

    // #endregion -- Constructor --
}

/**
 * Controller responsible for modifying the underlying BuildHealthOptionsState.
 */
export class BuildHealthOptionsController {
    // #region -- Private Members --

    readonly state: BuildHealthOptionsState;
    private lastSynchronize = -1;

    // #endregion -- Private Members --

    // #region -- Public Members --

    optionsChangeVersion = 0;

    // #endregion -- Public Members --

    // #region -- Constructor --

    constructor(state: BuildHealthOptionsState) {
        this.state = state;
        makeObservable(this);
    }

    private setOptionsChanged() {
        this.optionsChangeVersion++;
    }

    // #endregion -- Constructor --

    // #region -- Public API --

    /**
     * Toggles the state of the provided project. Will clear all other set projects.
     * @param id The id of the project to toggle.
     * @param name The name of the project.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleSingleProject(id: string, name: string) {
        this.state.enabledProjects = { [id]: name };
        this.setOptionsChanged();
    }

    /**
     * Toggles the state of the provided project.
     * @param id The id of the project to toggle.
     * @param name The name of the project.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleProject(id: string, name: string, enabled: boolean) {
        if (enabled) {
            this.state.enabledProjects[id] = name;
        } else {
            delete this.state.enabledProjects[id];
            this.clearStreams(true);
        }
        this.setOptionsChanged();
    }

    /**
     * Toggles the state of the provided stream. Will clear all other set streams.
     * @param id The id of the stream to toggle.
     * @param name The name of the stream.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleSingleStream(id: string, name: string) {
        this.clearStreams(true);
        this.state.enabledStreams[id] = name;
        this.setOptionsChanged();
    }

    /**
     * Toggles the state of the provided stream.
     * @param id The id of the stream to toggle.
     * @param name The name of the stream.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleStream(id: string, name: string, enabled: boolean) {
        if (enabled) {
            this.state.enabledStreams[id] = name;
        } else {
            delete this.state.enabledStreams[id];
            this.clearTemplates(true);
        }
        this.setOptionsChanged();
    }

    /**
     * Toggles the state of the provided template.
     * @param id The id of the template to toggle.
     * @param name The name of the template.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleTemplate(id: string, name: string, enabled: boolean) {
        if (enabled) {
            this.state.enabledTemplates[id] = name;
        } else {
            delete this.state.enabledTemplates[id];
            this.clearSteps();
        }
        this.setOptionsChanged();
    }

    /**
     * Toggles the state of the provided step.
     * @param id The id of the step to toggle.
     * @param name The name of the step.
     * @param enabled Whether it's enabled or not.
     */
    @action
    toggleStep(id: string, name: string, enabled: boolean) {
        if (enabled) {
            this.state.enabledSteps[id] = name;
        } else {
            delete this.state.enabledSteps[id];
        }
        this.setOptionsChanged();
    }

    /**
     * Changes the Job Count on the options.
     * @param newJobCount The new job count.
     */
    @action
    setJobCount(newJobCount: number) {
        this.state.stepOutcomeTotalJobs = newJobCount;
        this.setOptionsChanged();
    }

    /**
      * Clear all the projects tracked by the options.
      * @param cascade Whether to cascade this down to dependent options.
      */
    clearProjects(cascade?: boolean) {
        Object.keys(this.state.enabledProjects).forEach(key => {
            delete this.state.enabledProjects[key];
        });

        if (cascade) {
            this.clearStreams(cascade);
        }
    }

    /**
      * Clear all the streams tracked by the options.
      * @param cascade Whether to cascade this down to dependent options.
      */
    clearStreams(cascade?: boolean) {
        Object.keys(this.state.enabledStreams).forEach(key => {
            delete this.state.enabledStreams[key];
        });
        if (cascade) {
            this.clearTemplates(cascade);
        }
    }

    /**
      * Clear all the templates tracked by the options.
      * @param cascade Whether to cascade this down to dependent options.
      */
    clearTemplates(cascade?: boolean) {
        Object.keys(this.state.enabledTemplates).forEach(key => {
            delete this.state.enabledTemplates[key];
        });
        if (cascade) {
            this.clearSteps();
        }
    }

    /**
     * Clear all the steps tracked by the options.
     * @param cascade Whether to cascade this down to dependent options.
     */
    clearSteps() {
        Object.keys(this.state.enabledSteps).forEach(key => {
            delete this.state.enabledSteps[key];
        });
    }

    /**
     * Sycnrhonizes the options that are bound to UI elements, with the data observed by consumers of the option set.
     * This is important to keep separate as it allows us to control when we signal/flush a finalized set of options to the consumers.
     */
    @action
    synchronizeDerivedKeys() {
        if (this.lastSynchronize < this.optionsChangeVersion) {
            this.state.stepOutcomeEnabledStreamKeys = Object.keys(this.state.enabledStreams);
            this.state.stepOutcomeEnabledJobKeys = Object.keys(this.state.enabledTemplates).map(key => decodeTemplateKey(key).templateId);
            this.state.stepOutcomeEnabledStepKeys = Object.keys(this.state.enabledSteps).map(key => decodeStepKey(key).stepName);
            this.lastSynchronize = this.optionsChangeVersion;
        }
    }

    /**
     * Obtains a URLSearchParams representation of the current options.
     * @returns The URLSearchParams representation of the current options.
     */
    toNavigationQuery(): URLSearchParams {
        const params = new URLSearchParams(location.search);

        const projects = Object.keys(this.state.enabledProjects).join(",");
        const streams = this.state.stepOutcomeEnabledStreamKeys.join(",");
        const jobs = this.state.stepOutcomeEnabledJobKeys.join(",");
        const steps = this.state.stepOutcomeEnabledStepKeys.join(",");
        const jobCount = this.state.stepOutcomeTotalJobs.toString();

        if (!projects.length) return params;

        params.set(PROJECTS_URL_PARAM_NAME, projects);
        params.set(STREAMS_URL_PARAM_NAME, streams);
        params.set(TEMPLATES_URL_PARAM_NAME, jobs);
        params.set(STEPS_URL_PARAM_NAME, steps);
        params.set(JOBCOUNT_URL_PARAM_NAME, jobCount);

        return params;
    }

    // #endregion -- Public API --
}