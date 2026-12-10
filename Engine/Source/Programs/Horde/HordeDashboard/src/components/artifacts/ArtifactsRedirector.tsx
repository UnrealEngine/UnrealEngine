// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import React from 'react';
import { Navigate, useNavigate, useParams } from 'react-router-dom';
import { errorDialogStore } from '../error/ErrorStore';
import backend from '../../backend';
import { isNotFoundError } from '../../backend/Fetch';
import { getArtifactNotFoundText } from './ArtifactRetention';

function setDialog(title: string, message: string) {

   console.error(message);

   // the referring URL is the only clue to where a bad link came from
   message = `${message}\n\nReferring URL: ${encodeURI(window.location.href)}`

   errorDialogStore.set({

      title: title,
      message: message

   }, true);

}

function setError(artifactId: string, message: string) {

   setDialog(`Error Getting Artifact ${artifactId}`, message);

}

let redirecting = false;

// redirect from external source, where horde stream id, etc are not known by that application
export const ArtifactRedirector: React.FC = () => {

   const { artifactId } = useParams<{ artifactId: string }>();
   const navigate = useNavigate();

   const getData = async () => {
      try {
         // links here come from outside the dashboard and are often old, so an artifact cleaned up by
         // retention is an expected outcome rather than an error, and is reported as such below
         const data = await backend.getArtifactData(artifactId!, true);
         let key = data.keys.find(k => k.startsWith("job:") && k.indexOf("/step:") !== -1);
         let jobId = "";
         let stepId = "";
         if (key) {
            jobId = key.slice(4, 28);
            stepId = key.slice(-4)
         } else {
            key = data.keys.find(k => k.startsWith("job:"));
            if (key) {
               jobId = key.slice(4, 28);
            }
         }

         if (!jobId) {
            setError(artifactId!, "Unable to get job data");
         } else {
            let url = `/job/${jobId}`;
            if (stepId) {
               url += `?step=${stepId}&artifactId=${artifactId}`;
            } 
            navigate(url, { replace: true });
         }

      } catch (reason) {
         if (isNotFoundError(reason)) {
            setDialog("Artifact Not Found", getArtifactNotFoundText(artifactId!));
         } else {
            setError(artifactId!, "Error getting artifact data");
         }
      }
   }

   if (!artifactId) {
      setError("None", "No artifact id specified");
   } else {
      if (!redirecting) {
         redirecting = true;
         getData();
      }
   }

   return null;

}