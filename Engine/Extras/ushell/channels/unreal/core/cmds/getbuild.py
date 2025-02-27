# Copyright Epic Games, Inc. All Rights Reserved.

import sys
import unrealcmd
import tempfile
import json
import os
from peafour import P4
import urllib.request
import string

#-------------------------------------------------------------------------------
class GetBuild(unrealcmd.Cmd):
    """ Download a build/artifact from UE Cloud

Unless otherwise specified it is downloaded to <projectdir>/Staged/<platform>.

By default the latest build is downloaded. You can choose a specific build via --match as follows:
    * --match 8v93f39cvn3           - If you know the build id:
    * --match 1337                  - To search for the build cloest to a changelist
    * --match job=v99f3;step=39f983 - For advanced searching you can specify key values"""

    buildtype  = unrealcmd.Arg(str, "The type of build to download. Usually packaged or staged builds.")
    platform  = unrealcmd.Arg(str, "The platform of the build you want to download ")
    runargs  = unrealcmd.Arg([str], "Additional arguments to pass to the process being launched")

    project = unrealcmd.Opt("", "The project you want to download a build for. Defaults to the current project in ushell.")
    branch = unrealcmd.Opt("", "Branch/Stream to fetch data for, defaults to current p4 stream")
    namespace = unrealcmd.Opt("", "The namespace to use overriding what is defined in engine ini")
    host = unrealcmd.Opt("", "The host name of the server to connect to, defaults to your cloud storage server in engine ini")

    dest = unrealcmd.Opt("", "The directory to download the build to. Local contents will be overwritten. Defaults to `<projectdir>/Staged/<platform>`")
    match = unrealcmd.Opt("", "Either a build id (hexadecimal string), a changelist (number) or a key value seperate list of key=values you want to find a build for. e.g. changelist=1337;job=foo")

    def lookup_service_name(self):
        config = self.get_unreal_context().get_config()
        default = config.get("Engine", "StorageServers", "Default")
        if value := default.OAuthProviderIdentifier:
            return value
        else:
            cloud = config.get("Engine", "StorageServers", "Cloud")
            if value := cloud.OAuthProviderIdentifier:
                return value

    def lookup_namespace(self):
        config = self.get_unreal_context().get_config()
        default = config.get("Engine", "StorageServers", "Default")
        if value := default.BuildsNamespace:
            return value
        else:
            cloud = config.get("Engine", "StorageServers", "Cloud")
            if value := cloud.BuildsNamespace:
                return value

    def lookup_host(self):
        config = self.get_unreal_context().get_config()
        default = config.get("Engine", "StorageServers", "Default")
        host = ""
        if value := default.Host:
            host = str(value)
        else:
            cloud = config.get("Engine", "StorageServers", "Cloud")
            if value := cloud.Host:
                host=  str(value)

        # if host is a semicolon seperated list we parse out the first entry as zen cli does not yet support a list of hosts
        if host!= None and host.find(';') != -1:
            host = host.split(';')[0]

        return host

    def refresh_access_token(self):
        ue_context = self.get_unreal_context()
        engine = ue_context.get_engine()

        bin_type = "win-x64"
        if sys.platform == "darwin": bin_type = "osx-x64"
        elif sys.platform == "linux": bin_type = "linux-x64"

        bin_ext = ".exe"
        if sys.platform == "darwin": bin_ext = ""
        elif sys.platform == "linux": bin_ext = ""

        bin_path = engine.get_dir()
        bin_path /= f"Binaries/DotNET/OidcToken/{bin_type}/OidcToken{bin_ext}"
        if not bin_path.is_file():
            raise FileNotFoundError(f"Unable to find '{bin_path}'")

        service_name = self.lookup_service_name()
        if not service_name:
            raise ValueError("Unable to discover service name")

        token_dir = tempfile.TemporaryDirectory()
        token_file_path = f"{token_dir.name}/oidctoken.json"
        oidcargs = (
            "--ResultToConsole=true",
            "--Service=" + str(service_name),
            f"--OutFile={token_file_path}"
        )

        if project := ue_context.get_project():
            oidcargs = (*oidcargs, "--Project=" + str(project.get_path()))

        cmd = self.get_exec_context().create_runnable(bin_path, *oidcargs)
        ret, output = cmd.run2()
        if ret != 0:
            return False

        tokenresponse = None
        with open(token_file_path, "r") as token_file:
            tokenresponse = json.load(token_file)

        self._AccessToken = tokenresponse['Token']
        self.print_info("Cloud access token obtained.")

        return True

    def get_exec_context(self):
        context = super().get_exec_context()
        if hasattr(self, '_AccessToken') and self._AccessToken:
            context.get_env()["CloudAccessToken"] = self._AccessToken
        return context

    def complete_buildtype(self, prefix):
        return ["packaged", "staged"]

    def complete_platform(self, prefix):
        server_platforms = ("win64", "linux", "mac")
        for platform in unrealcmd.Cmd.complete_platform(self, prefix):
            yield platform
            if platform in server_platforms:
                yield platform + ".server"

    def complete_dest(self, prefix):
        prefix = prefix or "."
        for item in os.scandir(prefix):
            if item.is_dir():
                yield item.name + "/"

    def convert_platform(self, platform):
        return self.get_platform(platform).get_config_name()

    def convert_buildtype(self, build_type):
        if build_type == "packaged":
            return "packaged-build"
        elif build_type == "staged":
            return "staged-build"
        else:
            return build_type

    def _get_p4_stream(self):
        self.print_info("Checking Perforce stream")
        if branch := self.args.branch:
            print("User provided:", branch)
            return branch

        branch_dir = self.get_unreal_context().get_branch().get_dir()
        info = P4(d=str(branch_dir)).info().run()

        branch = getattr(info, "clientStream", None)
        if not branch:
            raise EnvironmentError("Unable to get Perforce client name")
        print("Using stream", branch)
        # massage the perforce stream name to match expectations, no initial / and - seperation between depot and stream
        return branch.lstrip('/').replace('/', '-')

    def get_build_id(self, build_id_arg):
        if len(build_id_arg) == 24 and all(char in string.hexdigits for char in build_id_arg):
            return build_id_arg
        return None

    def search_build(self, host, namespace, bucket, search_request):
        search_changelist = None
        if search_request.isnumeric():
            search_changelist = search_request
            print("Searching for build closest to changelist: " + str(search_changelist))
            search_request = "" # we special case handle the search for changelists

        # Run a search against the api to find builds that matches the request
        url = f"{host}/api/v2/builds/{namespace}/{bucket}/search"
        headers = {
            "Authorization" : f"Bearer {self._AccessToken}",
            "Content-Type" : "application/json"
        }

        query = {}
        for statement in search_request.split(';'):
            if statement.find('=') != -1:
                k, v = statement.split('=')
                query[k] = {"$eq": v}

        if search_changelist:
            query["commit"] = {"$lte": search_changelist}

        # we only need the first build found so limiting results to 1
        data = json.dumps({"query": query, "options": {"limit": 1}}).encode()
        request = urllib.request.Request(url, data=data, headers=headers)
        response = urllib.request.urlopen(request)
        body = response.read().decode()

        results = json.loads(body)["results"]
        if len(results) == 0:
            return (None, None, query)

        return (results[0]["buildId"], results[0]["metadata"], query)

    def main(self):
        ue_context = self.get_unreal_context()
        engine = ue_context.get_engine()
        project = self.args.project
        project_path = None
        if not project:
            project = ue_context.get_project().get_name()
            project_path = os.path.dirname(ue_context.get_project().get_path())

        platform = self.convert_platform(self.args.platform)
        build_type = self.convert_buildtype(self.args.buildtype)
        dest = self.args.dest
        if dest == "" and project_path:
            dest = os.path.join(project_path, self.args.buildtype, platform)

        build_id = self.get_build_id(self.args.match)
        branch = self._get_p4_stream()

        if self.args.namespace:
            namespace = self.args.namespace
        else:
            namespace = self.lookup_namespace()

        if self.args.host:
            host = self.args.host
        else:
            host = self.lookup_host()

        if not self.refresh_access_token():
            return False

        bucket = f"{project}.{build_type}.{branch}.{platform}".lower()

        if not host:
            return False
        if not namespace:
            return False

        if not build_id:
            self.print_info("Enumerating builds")
            # Search for build id
            (build_id, metadata, query) = self.search_build(host, namespace, bucket, self.args.match)
            if not build_id:
                return f"Failed to find any build that matches query {query} in namespace {namespace} and bucket {bucket}"
            else:
                build_name = metadata['name']
                print(f"Found build {build_id} - {build_name}")
        access_token_env_var = "CloudAccessToken"

        args = (
            "builds",
            "download",
            "--url=" + str(host),
            "--namespace=" + str(namespace),
            "--bucket=" + bucket,
            "--access-token-env=" + access_token_env_var,
            dest,
            build_id
        )

        bin_type = "Win64"
        if sys.platform == "darwin": bin_type = "Mac"
        elif sys.platform == "linux": bin_type = "Linux"

        bin_ext = ".exe"
        if sys.platform == "darwin": bin_ext = ""
        elif sys.platform == "linux": bin_ext = ""

        bin_path = engine.get_dir()
        bin_path /= f"Binaries/{bin_type}/zen{bin_ext}"
        if not bin_path.is_file():
            raise FileNotFoundError(f"Unable to find '{bin_path}'")
        args = (*args, *self.args.runargs)
        cmd = self.get_exec_context().create_runnable(bin_path, *args)
        result = cmd.run()
        return result
