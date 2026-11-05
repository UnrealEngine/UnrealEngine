# UBA Cloud: Unreal Build Accelerator helpers in your own cloud account

UBA Cloud lets UnrealBuildTool send compile work to short-lived spot machines in **your own** AWS account, with no Horde
server (or in GCP or Azure). You give it a cloud identity once; builds then start helpers when there is more work than your machine can do,
and every helper is gone when the build ends.

Status in UE 5.9: AWS, GCP and Azure providers and a loopback provider (for testing). Checked end to end against local
API fakes and the loopback provider; not yet run against a real cloud account. The first real run is a sandbox smoke run in a new
account (the uba-cloud skill, "The first run in a new account").

## How it works

```
Your workstation (UBT)                                   Your AWS account (one region)
  UBA executor ── UBA Cloud coordinator ── RunInstances (spot) ──> helper VMs (Linux + Wine + UbaAgent.exe)
  UBA server  <──── connects out to helper:7001 (encrypted with a per-build key) ───── helpers listen
```

- Helpers are Linux spot VMs that run the engine's own Windows `UbaAgent.exe` under Wine. Your workstation connects out
  to them, so it works behind NAT.
- Each build makes a new random encryption key. Helpers get it through their start-up script (user data) and accept
  connections only from your workstation's public IP.
- Helpers stop when idle, stop at the end of the build, and power off by themselves after `MaxSessionMinutes` even if
  your workstation crashes.

## 1. Prerequisites

- An AWS account and an IAM identity that is **not the root user**. The best option is AWS IAM Identity Center (SSO):
  `aws sso login --profile <name>`.
- Spot vCPU quota in your region for the instance types you use (default: c7i/c6i/c7a/m7i .8xlarge, 32 vCPUs each),
  and 2 on-demand vCPUs for the image bake's builder. New accounts often start with less Spot quota than one 32-vCPU
  helper: check it (AWS quota code `L-34B43A08`, "All Standard Spot Instance Requests"; GCP `CPUS` in the region; Azure
  "Total Regional Spot vCPUs") and ask for more, or use smaller helpers (section 5, `InstanceTypes`/`MachineType`/`VmSizes`).
- A helper image for **this engine's UBA version** (helper and host UBA versions must match). Setup bakes one by itself
  when the install has none for this version; it takes about 10 minutes:
  - it packs `UbaAgent.exe`, `UbaDetours.dll`, `UbaWine.dll.so`, `UbaAgent.toml` and `Engine/Extras/UBACloud/Images/
    {bake.sh,start-agent.sh}` into one archive (SHA-256 checked) and stages it in a private, temporary S3 bucket;
  - it starts one on-demand builder from Canonical's newest Ubuntu 24.04 image. The builder downloads the archive through a
    one-hour presigned URL (it has no credentials of its own), runs `bake.sh`, and powers off;
  - it creates the AMI, tagged `uba-cloud:install=<id>` and `uba-version=<UbaAgent.exe -version>`;
  - it terminates the builder and deletes the bucket whatever happens.

  `-Bake` forces a new image. `-ImageId=<ami>` uses an image you baked yourself.
- Upload speed: a full build sends several GB of inputs. Under about 100 Mbit/s upload, helpers may not pay off.

## 2. Credentials (no key in any file)

UBA Cloud looks for credentials in this order:

1. An AWS profile or SSO session (`Profile=` in the ini, `-Profile=`, or `AWS_PROFILE`), resolved through
   `aws configure export-credentials`.
2. The environment variables `AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY`, and `AWS_SESSION_TOKEN` if present.
3. A key stored in the OS keychain with `RunUBT.bat -Mode=UbaCloud -StoreKey`. It asks for the key with a hidden prompt
   and stores it in Windows Credential Manager. `-ForgetKey` removes it.

Root credentials are refused. Keys never go into ini files, logs, command lines, or helpers: logs replace secrets with
`<redacted>`. For least privilege, attach `Engine/Extras/UBACloud/Images/iam-policy-aws.json` to the identity. Fill in
`${UbaCloudRegion}`, `${UbaCloudInstallId}` and `${UbaCloudVpcArn}` (the VPC helpers run in, `arn:aws:ec2:<region>:<account>:vpc/<id>`).
Helpers get no IAM role, so the policy needs no `iam:PassRole`. The policy (review R5) lets RunInstances start only the
instance types it lists (the default `InstanceTypes` and the bake's `c6i.large`: edit both lists together) in that VPC;
CreateImage works only on instances tagged with the install id and makes only images and snapshots tagged with it; tags on
create must carry `uba-cloud:install` = the install id. Teardown deletes the images' snapshots as well.

## 3. Setup

```bat
Engine\Build\BatchFiles\RunUBT.bat -Mode=UbaCloud -Setup -Provider=Aws -Region=us-east-1 -Profile=<sso profile> ^
    -InstallId=<id> [-ImageId=<ami> | -Bake] [-EgressIp=<your public IP>] [-WriteConfig=<path to UserEngine.ini>]
```

`-Profile=` is optional: without it UBT takes the environment variables, then the key stored with `-StoreKey` (section 2).
`-EgressIp=` is needed only when setup cannot find your public address by itself (it asks `checkip.amazonaws.com`), or
when your network uses another address for outbound connections than that service sees.

Setup creates, all tagged `uba-cloud:install=<id>`:

- a security group that allows only TCP `HelperPort` (7001) from your public IP;
- a launch template with the image, IMDSv2 required, no instance profile, terminate on shutdown, and a 150 GB gp3 disk.

It then prints this block, or writes it with `-WriteConfig=`. Add it to your user config, for example
`%LOCALAPPDATA%\Unreal Engine\Engine\Config\UserEngine.ini` or a project's `Config/UserEngine.ini`:

```ini
[UbaController]
+Providers=Uba.Provider.Cloud

[Uba.Provider.Cloud]
Provider=Aws
Region=us-east-1
InstallId=<id>
LaunchTemplate=uba-cloud-<id>
MaxCores=256
MaxHelpers=8
MaxSessionMinutes=120
MonthlyBudgetUsd=1000
```

Run setup again whenever your public IP changes. It is idempotent: it adds the new IP, revokes every other address on the
helper port (an old address keeps no access), and keeps everything else. `-Doctor` reports a security group that admits
anything but one /32 on the helper port.

## 4. Build

Build as usual. When more work can run remotely than `QueueThreshold` (default 5) covers, UBT starts spot helpers,
staying within `MaxHelpers` and `MaxCores`. The build log shows:

```
UbaCloud: AWS identity arn:aws:iam::123456789012:user/... (AWS credentials from AWS profile '...')
UbaCloud: requested 2 helper(s) (Aws; queue weight 140; 2 live)
UbaCloud: helper i-0abc... (c6i.8xlarge, 32 cores, Running, 203.0.113.5:7001) connected
UbaCloud: 2 helper(s), 2 connected, 1.80 core-hours, estimated $0.05 (Aws)
```

## 5. Costs and limits

| Setting | Default | Meaning |
|---|---|---|
| `MaxHelpers` | 8 (at most 64) | helpers per build |
| `MaxCores` | 256 (at most 4096) | helper vCPUs per build |
| `CoresPerHelper` | 32 | the vCPUs requested per helper |
| `MaxSessionMinutes` | 120 | helpers power off after this, whatever happens |
| `MonthlyBudgetUsd` | 1000 | builds stop asking for helpers once the month's estimate reaches it |
| `PricePerCoreHourUsd` | 0.025 | used for the estimate |
| `AllowOnDemand` | False | spot only by default |
| `InstanceTypes` | c7i/c6i/c7a/m7i.8xlarge | tried in order when spot capacity is short |

- The estimate is a ledger of instance-seconds, in `%LOCALAPPDATA%\UnrealBuildAccelerator\Cloud\<id>\ledger.jsonl`. Each
  launch first adds the most its helpers can cost (`MaxSessionMinutes` plus 10 minutes), and the end of the build corrects
  it to the estimate, so a build that is killed or crashes still counts. The ledger is per user and machine: every
  workstation that shares an account has its own `MonthlyBudgetUsd`. Also set an AWS Budget alert on the account (GCP: a
  billing budget on the project); only Azure setup creates one for you.
- Rough figure: a full editor build that keeps 256 vCPUs busy for 10 minutes uses about 43 vCPU-hours, about $0.60-1.10 at
  list spot prices.

## 6. Status, doctor, teardown

```bat
RunUBT.bat -Mode=UbaCloud -Status   -InstallId=<id>   (live helpers, month-to-date estimate)
RunUBT.bat -Mode=UbaCloud -Doctor   -InstallId=<id>   (expired helpers, image UBA version vs this engine; exit 1 if any finding)
RunUBT.bat -Mode=UbaCloud -Teardown -InstallId=<id> [-KeepImages]
```

Give these the same `-Provider=`, `-Region=` (GCP: `-GcpProject=`/`-Zone=`; Azure: `-Subscription=`) and `-Profile=` as
setup, unless they are in a `[Uba.Provider.Cloud]` section UBT reads (the engine and user ini files, not an ini you wrote
elsewhere with `-WriteConfig=`). An unknown switch stops the mode before any cloud call.

- `-Status` lists helpers and the month's estimate only. The resources setup made (security group, launch template, the
  image and its snapshot) are found by the tag `uba-cloud:install=<id>`, for example in the console's Tag Editor; the
  image's snapshot (150 GB) is the only one that costs money while no build runs.
- `-Doctor` checks: helpers past their expiry, the security group admits only one /32 on the helper port, the launch
  template exists and its image exists and has this engine's UBA version. "0 finding(s)" means all of these passed.

Teardown removes everything of the install, in this order: helpers, launch template, security group, then images and their
snapshots. Each build also terminates helpers that an earlier build left past their `uba-cloud:expires` tag. Afterwards
remove the `[Uba.Provider.Cloud]` block (between the `; >>> UBA Cloud` and `; <<< UBA Cloud` lines that `-WriteConfig=`
writes) from your ini, or builds keep asking for helpers from a launch template that no longer exists.

## 7. Troubleshooting

| Log line | Cause and fix |
|---|---|
| `UbaCloud: not used this build (no AWS credentials)` | Run `aws sso login --profile <p>`, or use `-StoreKey`. |
| `... refusing the account's root credentials` | Use an IAM user, role or SSO identity instead. |
| `no LaunchTemplate in [Uba.Provider.Cloud]` | Run setup first. |
| `no c7i.8xlarge capacity ...; trying the next type` | Normal; add types to `InstanceTypes`. |
| `requested N helper(s)` but none connect | The security group does not allow your current IP (rerun setup), or the image's UBA version differs (`-Doctor`). |
| A helper connects but few or no actions show `[RemoteExecutor: ...]`, even with `-UBAForceRemote` | A helper's agent listens 1-2 minutes after launch, and `-UBAForceRemote` holds no work back until a helper has asked for some: a small build finishes on the local slots first. Normal for small builds; to test the cloud path, build with `-MaxParallelActions=1` (the sandbox smoke does). |
| `the estimated spend this month ... has reached MonthlyBudgetUsd` | Raise the budget or wait for next month. |

## 8. Testing without a cloud

- Loopback provider: `-UBACloudProvider=Loopback -UBACloudLoopbackHelpers=2` runs helpers as local agents.
- API fakes (a local server that answers the provider's API; not shipped with the engine): `-Endpoint=http://127.0.0.1:<port>/`
  on `-Mode=UbaCloud` verbs, `-UBACloudEndpoint=http://127.0.0.1:<port>/` on builds (loopback addresses only), on every
  call (an `Endpoint=` written by `-WriteConfig=` is read only from an ini UBT reads), plus `-EgressIp=` on setup. Put
  clearly fake test credentials in the environment of the UBT call only (for example `AWS_ACCESS_KEY_ID`,
  `AWS_SECRET_ACCESS_KEY`; GCP `UBA_CLOUD_GCP_TEST_TOKEN`; Azure `AZURE_*`).
- Unit tests: `UnrealBuildTool.Tests/UbaCloud` (one of them checks that `iam-policy-aws.json` allows every EC2 and STS
  action the AWS code calls).
- One build with other settings than the ini (tests, smokes): `-UBACloudProvider=`, `-UBACloudInstallId=`,
  `-UBACloudLaunchTemplate=`, `-UBACloudRegion=`, `-UBACloudGcpProject=`, `-UBACloudZone=`, `-UBACloudAzureSubscription=`,
  `-UBACloudMaxHelpers=`, `-UBACloudMaxSessionMinutes=`, `-UBACloudCoresPerHelper=`, `-UBACloudInstanceTypes=` (AWS),
  `-UBACloudMachineType=` (GCP), `-UBACloudVmSizes=` (Azure), `-UBACloudEndpoint=` (loopback API fakes only). Never a
  credential.
- A sandbox smoke run in a new account: status, setup
  (with the bake), a forced-remote build of a small target with one 8-vCPU helper, status, doctor, teardown and a log scan
  for secrets. The same steps run against the API fakes.

## 9. GCP

GCP works the same way: SPOT VMs from your own helper image, in one zone of your project.

- **Credentials.** The default is Application Default Credentials through gcloud
  (`gcloud auth application-default login`; a user login, service-account impersonation or Workload Identity
  Federation). The alternative is a service-account key kept in the OS keychain:
  `RunUBT.bat -Mode=UbaCloud -StoreKey -Provider=Gcp -InstallId=<id> -KeyFile=<key.json>`; delete the file afterwards.
- **Setup.**
  `RunUBT.bat -Mode=UbaCloud -Setup -Provider=Gcp -GcpProject=<project> -Zone=us-central1-a -InstallId=<id> [-ImageId=<image>]`.
  - It creates the firewall rule `uba-cloud-<id>`: tcp `HelperPort` from your public IP, to instances with the network tag
    `uba-cloud-<id>`. Running setup again replaces the address.
  - It prints the `[Uba.Provider.Cloud]` block (`Provider=Gcp`, `GcpProject`, `Zone`, `LaunchTemplate=<image>`,
    `MachineType`).
- **The image.** Setup bakes it by itself when the install has none for this UBA version, as on AWS:
  - it uploads the same archive to a temporary private bucket (uniform access, public access prevented), and lets the
    project's default compute service account read that bucket only (`roles/storage.objectViewer` on the bucket; projects
    whose organisation policy stops that account's automatic Editor grant would otherwise fail the bake);
  - it starts one standard e2-standard-2 builder from the `ubuntu-2404-lts-amd64` family, with the project's default service
    account limited to `devstorage.read_only`. The builder fetches the archive with a metadata-server token (nothing secret
    in its metadata), runs `bake.sh` and powers off;
  - it creates the image from the stopped boot disk, labelled `uba-cloud-install` and `uba-version`, in family
    `uba-helper-<id>`;
  - it deletes the builder and the bucket.

  `-Bake` forces a new image; `-ImageId=<image>` uses your own.
- **Helpers.** Each helper is created with `instances.bulkInsert`, with `provisioningModel=SPOT`,
  `instanceTerminationAction=DELETE` and `maxRunDuration` = `MaxSessionMinutes`, so GCP deletes it even if your workstation
  dies. Each carries the labels `uba-cloud-install`, `uba-cloud-session` and `uba-cloud-expires`, and the session key in
  its `startup-script`.
- **Status, doctor and teardown** work as for AWS, with `-Provider=Gcp -GcpProject=... -Zone=...`. Teardown removes the
  helpers, the firewall rule and the install's images.
- **Testing.** A Compute Engine API fake with `-UBACloudProvider=Gcp -UBACloudEndpoint=http://127.0.0.1:<port>/`
  (loopback endpoints only).

## 10. Azure

Azure works the same way: Spot VMs from your own helper image, in one resource group of your subscription.

- **Credentials** (in this order):
  1. the Azure CLI login: `az login` (a user, or `az login --service-principal`); UBT asks the CLI for a Resource Manager
     token;
  2. a service principal in the standard environment variables `AZURE_TENANT_ID`, `AZURE_CLIENT_ID`, `AZURE_CLIENT_SECRET`
     (and `AZURE_SUBSCRIPTION_ID`);
  3. a service principal kept in the OS keychain:
     `RunUBT.bat -Mode=UbaCloud -StoreKey -Provider=Azure -InstallId=<id> [-Subscription=<id>]` asks for the tenant id, the
     application (client) id and the subscription id, then the client secret at a hidden prompt. With
     `-KeyFile=<sp.json>` it reads the JSON that `az ad sp create-for-rbac` printed instead; delete the file afterwards.
     `-ForgetKey -Provider=Azure` removes it.

  UBT exchanges the client secret for a one-hour token (OAuth2 client credentials) and never writes either anywhere.
- **Least privilege.** `Engine/Extras/UBACloud/Images/azure-role-uba-cloud.json` is a custom role for one resource group.
  Fill in `${UbaCloudSubscriptionId}` and `${UbaCloudInstallId}`, then:
  ```bat
  az group create -n uba-cloud-<id> -l eastus
  az role definition create --role-definition azure-role-uba-cloud.json
  az ad sp create-for-rbac -n uba-cloud-<id> --role "UBA Cloud helpers (<id>)" --scopes /subscriptions/<sub>/resourceGroups/uba-cloud-<id>
  ```
  The principal can then touch nothing outside that group. It cannot assign roles or create managed identities.
- **Setup.**
  `RunUBT.bat -Mode=UbaCloud -Setup -Provider=Azure -Subscription=<id> -Region=eastus -InstallId=<id> [-ImageId=<image id>]`.
  It creates (or updates), all tagged `uba-cloud-install=<id>`:
  - the resource group `uba-cloud-<id>`;
  - the network security group `uba-cloud-<id>-nsg` with one inbound rule: TCP `HelperPort` from your public IP. Azure's
    default rules deny all other inbound traffic from the internet. Running setup again replaces the address;
  - the virtual network `uba-cloud-<id>-vnet` with one subnet, `helpers`, bound to that NSG.

  It prints the `[Uba.Provider.Cloud]` block (`Provider=Azure`, `AzureSubscription`, `Region`, `LaunchTemplate=<image
  resource id>`, `VmSizes`). The subscription id is not a secret.
- **The image.** A managed image in the group, tagged `uba-cloud-install=<id>` and `uba-version=<UbaAgent.exe -version>`.
  Setup finds it by those tags, or bakes one by itself when there is none for this UBA version (about 10 minutes):
  - it creates a temporary storage account in the group: no public blob access, HTTPS and TLS 1.2 only, one private
    container `bake`;
  - it uploads the same archive as on AWS and GCP (SHA-256 checked) with a write-only SAS for that one blob, valid one hour;
  - it starts one standard (not Spot) Standard_D2s_v5 builder from Canonical's Ubuntu 24.04 LTS image. The builder has no
    managed identity and no password login. It downloads the archive with a read-only SAS for that one blob (one hour,
    redacted from logs), runs `bake.sh`, deprovisions the Azure agent's per-VM state and powers off;
  - it deallocates and generalizes the builder and creates the image from it;
  - it deletes the builder (with its NIC, IP and disk) and the storage account, whatever happens.

  The account key never leaves Azure Resource Manager: UBT asks Resource Manager for one service SAS per blob
  (`ListServiceSas`); it never lists keys and never makes an account SAS. `-Bake` forces a new image;
  `-ImageId=<image resource id>` uses your own.
- **Helpers.** Each helper has its own Standard public IP and NIC on the `helpers` subnet. Each is a VM with `priority=Spot`,
  `evictionPolicy=Delete` and `maxPrice=-1` (never above the on-demand price), from your image. Its NIC, IP and OS disk have
  `deleteOption=Delete`, so they go with the VM.
  - It has no managed identity, so it carries no Azure credentials.
  - Password login is off, and its SSH key is generated per build and thrown away, so nobody can log in.
  - The session key is in its customData.
  - Tags: `uba-cloud-install`, `uba-cloud-session`, `uba-cloud-expires`.
  - `VmSizes` (default `Standard_F32s_v2, Standard_D32as_v5, Standard_D32s_v5, Standard_F32as_v6`) is tried in order when Spot
    capacity or quota is short.
- **When your workstation dies.** Azure has no maximum lifetime for a VM. Each helper therefore gets an auto-shutdown
  schedule at `MaxSessionMinutes`. The schedule deallocates the VM, which stops compute billing; only its disk costs
  until the next build's orphan sweep or `-Teardown` deletes it.
- **Budget.** Setup also creates (or updates) the Cost Management budget `uba-cloud-<id>` on the group at
  `MonthlyBudgetUsd` (default $1000 a month, from the first of this month). It alerts at 80 % and 100 % of the actual cost
  and at 100 % of the forecast. The alerts go to the signed-in user's e-mail (from the `az login` token), or to
  `-AlertEmail=<address>`. A service principal has no e-mail, so without `-AlertEmail=` they go to the group's Owners.
  This is the cloud's own line of defence beside UBT's ledger (which stops asking for helpers at the same amount).
  Teardown leaves the budget on the empty group; it costs nothing. If the subscription's offer has no budgets, setup
  warns and goes on.
- **Status, doctor and teardown** work as for AWS, with `-Provider=Azure -Subscription=<id>`.
  - Doctor also checks that the NSG has only the single /32 rule, and that the budget exists at `MonthlyBudgetUsd`.
  - Teardown removes the helpers and their schedules, then the NICs, IPs, network and NSG, a bake's leftover storage
    account, then the images (`-KeepImages` keeps them). It leaves the empty group (and its budget), because deleting
    the group would delete the role assignment scoped to it.
- **Testing.** An API fake of Resource Manager and the Entra ID token endpoint with
  `-UBACloudProvider=Azure -UBACloudEndpoint=http://127.0.0.1:<port>/` (loopback endpoints only; with an endpoint set,
  UBT never asks the Azure CLI or the keychain, so no real credential reaches a test).

## 11. Paste one credential: what each cloud needs, its scope, and rotation

Prefer a sign-in that leaves no long-lived secret on the machine: AWS IAM Identity Center (`aws sso login`), GCP
Application Default Credentials (`gcloud auth application-default login`), or the Azure CLI (`az login`). When you
paste a key instead, UBT keeps it in the OS keychain (Windows Credential Manager, this user on this machine) and nowhere
else. The prompt hides the secret, and a key is never read from a pipe or the command line.

| Cloud | The one credential to paste | Command | Scope it to | Rotate |
|---|---|---|---|---|
| AWS | an IAM user's access key pair (`AKIA...` id and secret) | `-StoreKey` (id, then the secret at a hidden prompt) | an IAM user (never root) with `iam-policy-aws.json` only, one region and install | every 90 days at most: create the second key, `-StoreKey` it, check `-Status`, deactivate then delete the old one in IAM |
| GCP | a service-account JSON key | `-StoreKey -Provider=Gcp -KeyFile=<key.json>`, then delete the file | a service account with the custom role `Engine/Extras/UBACloud/Images/gcp-role-uba-cloud.yaml` on one project only (`gcloud iam roles create ubaCloudHelpers --project <p> --file gcp-role-uba-cloud.yaml`; best with an IAM condition limiting storage to buckets named `uba-cloud-bake-*`), plus `roles/iam.serviceAccountUser` on the project's default compute service account (the bake builder runs as it); never Owner/Editor; helpers run with no service account | every 90 days at most: `gcloud iam service-accounts keys create`, `-StoreKey` the new file, check `-Status`, then `keys delete` the old one; or turn keys off and use ADC |
| Azure | a service principal (tenant id, client id, client secret, subscription id) | `-StoreKey -Provider=Azure` (ids, then the secret at a hidden prompt) or `-KeyFile=<az ad sp create-for-rbac output>` | `azure-role-uba-cloud.json` assigned at the `uba-cloud-<id>` resource group only | set a short secret lifetime (`--years 1` at most, 90 days better): `az ad sp credential reset --append`, `-StoreKey` the new secret, check `-Status`, then delete the old credential |

If a key ever appears where it should not (a chat, a log, a file, a screenshot), rotate it at once: delete it in the
cloud console, then `-ForgetKey`.
