---
name: uba-cloud
description: Turn on, check and remove Unreal Build Accelerator helpers in the user's own AWS, GCP or Azure account (UBA Cloud) for UBT builds, without ever handling the user's cloud keys. Use when a user asks to speed up Unreal builds with cloud machines, to set up "UBA with my AWS key" (or a GCP service account, or an Azure service principal), to check what UBA Cloud costs or has left running, or to tear it down.
---

# UBA Cloud for agents

UBA Cloud makes UBT send compile work to spot VMs in the **user's** AWS, GCP or Azure account (`-Provider=Aws|Gcp|Azure`). The user docs are
`Engine/Extras/UBACloud/Docs/Cloud.md`. This skill is the agent's checklist.

## Rules (never break them)

1. **Never handle a key.** Never ask the user to paste an access key into chat. Never put a key in a file, a command line,
   an environment variable you set, or a log. The user signs in themselves in their own terminal: `aws sso login`,
   `gcloud auth application-default login` or `az login`, or pastes one credential into
   `RunUBT.bat -Mode=UbaCloud -StoreKey [-Provider=Gcp|Azure]` (a hidden prompt; it goes to the OS keychain). Cloud.md
   section 11 lists what each cloud needs, its scope and how to rotate it. If a key appears anywhere you can see it, stop and tell the user to rotate it.
2. **Spend is the user's decision.** Before the first setup, tell the user the caps they will get (`MaxHelpers`,
   `MaxCores`, `MonthlyBudgetUsd` (default $1000 a month; on Azure setup also creates a Cost Management budget at that
   amount that alerts the signed-in user, or `-AlertEmail=`), spot only) and get a clear yes. Do not raise caps or set `AllowOnDemand=True` without asking.
3. **Leave nothing behind.** After a trial, offer `-Teardown`, and run `-Status` and `-Doctor` when the user asks what is
   running or what it costs.
4. **Never the root user, never broad roles.** On AWS, an IAM identity with `Engine/Extras/UBACloud/Images/iam-policy-aws.json`
   (root is refused). On Azure, a service principal with `azure-role-uba-cloud.json` at the `uba-cloud-<id>` resource
   group only, never Owner or Contributor on the subscription. On GCP, a project-scoped service account with
   `gcp-role-uba-cloud.yaml` (plus `roles/iam.serviceAccountUser` on the default compute service account, for the bake),
   never Owner or Editor.

## Steps

1. **Check the prerequisites with the user:** region, spot vCPU quota (a new account often has less than one 32-vCPU
   helper needs: ask for more, or set smaller `InstanceTypes`/`MachineType`/`VmSizes`), an IAM identity (SSO preferred), and an upload of at
   least about 100 Mbit/s. Setup bakes a helper image for this engine's UBA version by itself (about 10 minutes, one
   on-demand builder and a temporary bucket, removed afterwards); tell the user before it does.
2. **The user signs in** in their own terminal (rule 1). Then check: `RunUBT.bat -Mode=UbaCloud -Status -InstallId=<id>
   -Region=<r> [-Profile=<p>]` (`-Profile=` only for an SSO/CLI profile; a key stored with `-StoreKey` needs none). It
   must print an identity that is not root. Pass the same `-Provider=`/`-Region=` (GCP, Azure: their ids) to every verb.
3. **Setup** (after the user's yes on the caps):
   `RunUBT.bat -Mode=UbaCloud -Setup -InstallId=<id> -Region=<r> [-Profile=<p>]` (add `-ImageId=<ami>` to use an existing
   image; `-EgressIp=<address>` when setup cannot find the public address). Show the user the printed
   `[Uba.Provider.Cloud]` block (with `-WriteConfig=<ini>` it is written there instead: show that file) and add it where
   they want (their `UserEngine.ini`, or a project's). On a shared build machine, write it to a project or tree config,
   never to a machine-wide file other engines read.
4. **Build** as usual. In the build log, `UbaCloud: helper ... connected` and `[RemoteExecutor: ...]` action lines mean it
   works. The last UbaCloud line gives core-hours and an estimated cost.
5. **Check**: run `-Doctor` (exit 1 means findings: expired helpers, or the image's UBA version does not match this engine:
   bake a new image).
6. **Remove**: `-Teardown -InstallId=<id>` (add `-KeepImages` to keep the AMI), then `-Status` to confirm 0 helpers, and
   remove the `[Uba.Provider.Cloud]` block from the ini it was added to (between `; >>> UBA Cloud` and `; <<< UBA Cloud`).
   `-Status` shows helpers only; setup's own resources carry the tag `uba-cloud:install=<id>` (Cloud.md section 6).

## The first run in a new account

A sandbox smoke run, first as a plan with its caps, then for real:
setup with the bake, one forced-remote build with one 8-vCPU helper, teardown, and a check that nothing is left and
no secret is in the logs. The user runs it after signing in. The least-privilege
policies are in Images (iam-policy-aws.json, gcp-role-uba-cloud.yaml, azure-role-uba-cloud.json).

## Testing without the user's account

- `-UBACloudProvider=Loopback -UBACloudLoopbackHelpers=2` on a build: the helpers are local agents (no cloud, no cost).
- Local API fakes for EC2, Compute Engine and Resource Manager (not shipped with the engine): `-Endpoint=http://127.0.0.1:<port>/` on the
  `-Mode=UbaCloud` verbs and `-UBACloudEndpoint=http://127.0.0.1:<port>/` on builds, on every call, plus `-EgressIp=` on
  setup. Clearly fake test credentials go in the environment of that UBT call only (Cloud.md section 8); this is the one
  exception to rule 1, and only for values that are not keys of any account.
