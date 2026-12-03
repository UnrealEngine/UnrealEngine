# UnrealCloudDDC

UnrealCloudDDC - A Distributed storage service for use with Unreal Engine

# Components 

* UnrealCloudDDC - The service implementing most of the logic

# Chart Values

We recommend using a base value file for your general settings and then having a secondary values file for per-region settings. See example-values-base.yaml and example-values-base-A.yaml for a example of such a setup.

## Globals

| Name | Description | Possible Values |
| ------------- |:-------------:| -----:|
| cloudProvider | Which cloud provider this will be deployed on, impacts which services we interact with. | AWS or Azure |
| awsRegion | Only used for AWS cloud, which region you expect the services to be in | AWS Region format |
| awsRole | How to assume a IAM role in AWS. AssumeRoleWebIdentity assumes a kubernetes service account with a mapped IAM role. AssumeRole will explicitly run a assume role call on the arn. | AssumeRoleWebIdentity / AssumeRole / Basic |
| awsRoleArn | The arn of a AWS role to assume if using AssumeRole for awsRole | A valid ARN | 
| siteName | The name of this particular site within your cluster of Jupiter nodes. Should be unique amongst all your jupiter sites and is used to understand were a record has been replicated | Any globally unique value |


## Resolving secrets

UnrealCloudDDC supports resolving secrets for some configuration fields. The fields are:
* ServiceCredentials.OAuthClientId
* ServiceCredentials.OAuthClientSecret
* azureBlobStore.ConnectionString
* Scylla.ConnectionString

A secret can be just the raw text string if you want to (not recommended as this puts the secret in clear text in your kubernetes objects and in logs as well as the values files) instead we support using cloud specific formats for resolving the secrets.

### Resolving secret in AWS

The expected format for the secret string is:
`aws!<arn>|<secret-value>`

A example could look a bit like this:
`aws!arn:aws:secretsmanager:region-A:<aws-account-number>:secret:ddc-storage-oktaaccount|client_secret`

### Resolving secret in Azure

The expected format for the secret string is:
`akv!<vault-name>|<secret-name>`

A example could look a bit like this:
`akv!ddc-storage-keyvault|client_secret`


## Authentication setup
See [Authentication and Authorization](../../docs/authentication.md) for identity-provider and namespace-permission configuration.


## Scylla configuration

See [ScyllaDB storage setup](../../docs/storage-backends.md#scylladb-recommended) and the [Scylla configuration reference](../../docs/configuration.md#scylla).

Scylla will require a connection string of where to connect to. Notice that scylla will find the layout of the cluster itself so you only need to point it to one node and it will find the best nodes to query. Example: `Contact Points=your-scylla-dns.your-domain.com;;Default Keyspace=jupiter;`

Each region also needs to setup some configuration of the local table (we keep a table that is not replicated within the cluster for data that is unique to each region):

```
    LocalKeyspaceReplicationStrategy:
      class : "NetworkTopologyStrategy"
      region-A : 2
      region-B: 0
    LocalDatacenterName: "region-ABC"
    LocalKeyspaceSuffix: "abc"
```
The local keyspace suffix is appened to the keyspace (database) name to make it globally unique.
The local datacenter name is used to make sure we attempt to query the local data center before hitting remote nodes and should be the name of the DC in scylla (usually the same name as the region name from your cloud provider) 
LocalKeyspaceReplicationStrategy should always be set to `NetworkTopologyStrategy` class and then you need to enumerate all the regions that exists - setting them to 0 except for the region which you are creating the configuration for (that should be set to 2).

## Enabling the worker deployment
You can enable the worker deployment by setting
```
worker:
  enabled: true
```
We generally recommend using this as it moves background task of a separate deployment that doesnt take capacity away from your api serving.

Do note that any configuration override that is specified for your api deployment will
need to be duplicated if it also applies to the worker, if it is not specified under the global section. Most commonly this would be configuration with connection strings like `Scylla` and `S3`.

## DataStore namespace selectors

Both `config.Replication.Replicators` (API) and `worker.config.Replication.Replicators` accept the following entry; configure only the role(s) that should perform this replication:

```yaml
ReplicatorName: source-metadata
Version: DataStore
SourceSite: source
NamespacesToReplicate: ["*", "!*.user-builds", "!*.temp-builds"]
DataStoreTableTypes: [Ref, Cid]
MaxParallelReplications: 64 # Must cover the resolved physical job count.
```

Omit the legacy singular `Namespace` field when supplying a list. Quote selectors: `*` and `!` have YAML meanings. Wildcards expand concrete `global.namespaces.Policies` keys at process startup, excluding the fallback `*` policy and internal namespace. Exclusions win regardless of order; exclusion-only and empty resolved selections fail startup. Changes require restart.

**A CID pool is skipped if no selected namespace uses it; otherwise its whole contents replicate once**, including mappings used only by excluded namespaces. Use separate pools for strict regional-only metadata. This example excludes suffixes for every project, not names such as `fortnite.user-builds.archive`; it does not change separate Blobs replication. See [DataStore replication](../../docs/datastore.md#wildcard-selection-and-cid-pools) for literal compatibility, worker budgeting and restart/checkpoint behavior.
