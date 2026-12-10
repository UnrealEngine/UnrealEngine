// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import dashboard from "../../backend/Dashboard";
import { getArtifactTypeSubject } from "./ArtifactTypes";

// Artifact deletion leaves no tombstone on the server, so the dashboard can never state with
// certainty why an artifact is missing.  The server tells us the global retention policy for the
// artifact types it knows about (GetDashboardConfigResponse.artifactTypeInfo), which is enough for
// a hedged hint, but not enough for a verdict:
//
//    - keepCount is not exposed, and evicts by count regardless of age
//    - project and stream level ArtifactTypes override the global list we are given
//    - RetentionOptions.EnableArtifactExpiration is not exposed
//    - the orphaned stream sweep deletes everything after 5 days, ignoring policy
//    - a type with no policy at all is kept forever
//
// The wording below stays hedged for those reasons, even when a keepDays value is known.

/** Retention window for an artifact type, if the server told us about that type.  Zero is a window the
 *  server allows and means the next sweep, so it is distinct from no policy at all. */
export const getArtifactKeepDays = (type?: string): number | undefined => {
   return type ? dashboard.getArtifactTypeInfo(type)?.keepDays : undefined;
}

/** Retention window as a display phrase, ie "about 21 days", or undefined when no policy is known.  A
 *  zero day window is legal and sweeps on the next pass, which reads as "less than a day". */
export const getArtifactRetentionText = (type?: string): string | undefined => {

   // a null keepDays is out of contract for GetDashboardArtifactTypeResponse, though it costs nothing
   // to read one as no policy rather than as a zero day window
   const keepDays = getArtifactKeepDays(type);
   if (typeof keepDays !== "number") {
      return undefined;
   }

   if (keepDays <= 0) {
      return "less than a day";
   }

   return `about ${keepDays} day${keepDays === 1 ? "" : "s"}`;
}

/** Whether a known retention window has elapsed for an artifact produced at the given time.  Returns
 *  false whenever the window or the reference time is unknown, so callers never assert an expiry
 *  which cannot be backed up.  A zero day window has elapsed as soon as the artifact exists. */
export const isArtifactRetentionElapsed = (type?: string, referenceTime?: string | Date): boolean => {

   // typeof rather than a check against undefined for the same reason as above, and it matters more
   // here: a null window multiplies out to zero milliseconds, which expires everything already uploaded
   const keepDays = getArtifactKeepDays(type);
   if (typeof keepDays !== "number" || !referenceTime) {
      return false;
   }

   return (Date.now() - new Date(referenceTime).getTime()) > (keepDays * 86400000);
}

/** Hedged explanation for an artifact which the job graph declared, though the server does not have
 *  it.  displayName is the friendly name for the artifact, where one is known.  The two possible
 *  causes are always given, as the dashboard cannot tell them apart, and the retention window is
 *  appended whenever the server told us one for the type. */
export const getArtifactUnavailableText = (type?: string, displayName?: string): string => {

   const subject = displayName ? `The ${displayName} artifact` : "This artifact";
   const retention = getArtifactRetentionText(type);

   if (retention) {
      return `${subject} is not available. It may not have been produced by this step, or may have been cleaned up. ${getArtifactTypeSubject(type)} are kept for ${retention}.`;
   }

   return `${subject} is not available. It may not have been produced by this step, or may have been cleaned up by artifact retention.`;
}

/** Explanation for an artifact which is absent while its step is still running, where retention
 *  cannot be the cause.  A step registers an artifact with the server when its upload begins rather
 *  than when it completes, and an artifact which has not finished uploading is reported as missing
 *  exactly like one which was never created, so an absence says nothing until the step is done. */
export const getArtifactPendingText = (displayName?: string): string => {

   const subject = displayName ? `The ${displayName} artifact` : "This artifact";
   return `${subject} is not available yet. This step is still running, so it may not have been produced, or may still be uploading.`;
}

/** Hedged explanation for an artifact id the server does not have, where nothing beyond the id is
 *  known.  Used for links from outside the dashboard, which carry no type to look up a policy for. */
export const getArtifactNotFoundText = (artifactId: string): string => {
   return `Artifact ${artifactId} was not found on the server. It may have been cleaned up by artifact retention, or the link may be incorrect.`;
}

/** Shown when the request for an artifact failed rather than reporting the artifact as absent.  Only a
 *  404 is evidence that an artifact is gone, so a server or connection error must not be presented as
 *  one, and the failure itself is already reported by the fetch layer. */
export const artifactLoadFailedText = "Unable to load this artifact. The server returned an error rather than reporting the artifact as missing, so it may still be available. See the reported error for details.";

/** Explanation for a path which the artifact listed a moment ago and no longer has, ie a storage ref
 *  swept while the browser sat open on it.  The browser stays on the listing it already has, so the
 *  wording has to say the listing is stale rather than that the whole artifact has gone. */
export const getArtifactPathGoneText = (path: string): string => {

   const subject = path?.length ? `"${path}"` : "The root of this artifact";
   return `${subject} is no longer on the server. It may have been cleaned up by artifact retention while this browser was open, so the listing shown here may be out of date.`;
}

/** Shown when browsing to a path failed for some reason other than the path being gone, so nothing can
 *  be concluded about it and the browser stays where it was. */
export const artifactBrowseFailedText = "Unable to open that folder. The server returned an error rather than reporting the folder as missing, so it may still be there. See the reported error for details.";
