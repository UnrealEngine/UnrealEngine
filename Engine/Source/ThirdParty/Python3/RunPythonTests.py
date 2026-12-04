# Copyright Epic Games, Inc. All Rights Reserved.
"""
Runs the engine's Python tests after a Python upgrade, in two levels:

    python Engine/Source/ThirdParty/Python3/RunPythonTests.py --level smoke --out <results>
    python Engine/Source/ThirdParty/Python3/RunPythonTests.py --level full --out <results> \
        --plugin-tests <folder> --plugin-project <PySmoke.uproject> [--baseline <index.json>] \
        [--plugin-project-packaged <PySmokePackaged.uproject>]    # FortniteGame branches

Any Python 3.9 or later runs it (not the engine's: the editor is what's under test). Build the editor first
(UnrealEditor and ShaderCompileWorker, with -Project=<the project> so its plugins are built too).

  smoke  rsync: a dry run of Engine/Build/Rsync/RsyncEngine.txt (the filter remote Mac builds copy the engine with)
         over a scratch tree, checking the Python files UBT reads at rules time on the Mac are sent. No editor.
         pycontent: with the engine's Python, compiles every .py under every Content/Python folder (engine, every
         plugin, enabled or not, and each project beside Engine) and checks its imports. A syntax error or a stdlib
         module removed in 3.12/3.13 fails in any file. A name a stdlib module no longer has, or a stdlib module or
         name that only some platforms' Python has, used at import time with no platform check, fails when editor
         startup runs the file (an init_unreal.py, a project's StartupScripts, or a module they import). Everything
         else found is listed in pycontent.txt, including Python 2 implicit relative imports (a bare import of a
         module beside the file in a package, which Python 3 only finds if that folder is on sys.path). Which platforms have a stdlib name comes from the engine's Python trees (each platform's
         stdlib sources, extension modules and core library), so every host checks every platform. No editor; seconds.
         packaged: FortniteGame's PythonDependenciesPackaged (its editor's Python packages, prebuilt and shipped through
         p4; skipped when there's no FortniteGame). Every synced Lib/<Platform> folder's packages must be built for the
         Python PythonVersions.txt selects for that platform (WHEEL tags: pure, abi3 up to it, or that version), and the
         host's folders must import with the engine's Python, as the import check of the tree's builder
         (pip-install-hashes build_packaged.py) does. A tree left on an older Python fails here: rebuild it with the
         Collab Hub skill fn-python-dependencies-packaged. No editor; about a minute (torch).
         Then the commandlet smoke test (_python_script_plugin_tests/commandlet_smoke.py, -run=pythonscript, the way a
         build machine runs Python): interpreter startup, the stdlib modules the engine relies on, the unreal
         module. Minutes. Run it first on every platform, after every build that changes Python.
  full   The smoke level, then:
           plugins     the Python plugin tests (the editor's own pip install of every Python plugin, then each ML
                       plugin's Python run for real). Their scripts are the Collab Hub artifact
                       python-upgrade/tests/plugin-smoke-scripts (download them to --plugin-tests, outside the
                       engine tree; the project they use is made by their make_project.py).
           plugins_packaged  FortniteGame only (skipped elsewhere): the plugin tests again, on a second project
                       (make_project.py --packaged, --plugin-project-packaged) that also enables FortniteGame's
                       PythonDependenciesPackaged, the way the Fortnite editor runs. The pip install must leave the
                       packaged tree's packages alone, the editor must import them from that tree, and every test
                       must pass with them.
           automation  Editor.Python+System.Plugins.PythonScriptPlugin+Animation.MLDeformer (--filter to change
                       it), with the renderer unless --nullrhi. Animation.MLDeformer adds a real ML Deformer training
                       run on large content (TrainingProcess: a NeuralMorphModel on the Rampage mesh, 500
                       iterations). With --baseline (an earlier run's index.json), tests missing or with a different
                       result are failures.
         About an hour, most of it the plugin tests' pip install and the automation run.

Python package pins (do requested versions install, what does a new wheel need) aren't tested here: that's the
TPS audit process's install test, which doesn't need an engine build.

Each step passes when: exit code 0, its own result line or report says so, no "LogPython: Error" line, the log ends
with a clean shutdown ("LogExit: Exiting.", or for the automation run "TestExit: Automation Test Queue Empty") and no
new crash folder. Writes <out>/summary.json and each step's logs,
prints a table. Exit code 0 when every step passed, 1 otherwise, 2 when it couldn't run (no editor, missing inputs).
"""
import argparse
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ENGINE_ROOT = os.path.normpath(os.path.join(HERE, '..', '..', '..', '..'))
SMOKE_SCRIPT = os.path.join(ENGINE_ROOT, 'Engine', 'Plugins', 'Experimental', 'PythonScriptPlugin', 'Content', 'Python',
                            '_python_script_plugin_tests', 'commandlet_smoke.py')
DEFAULT_PROJECT = os.path.join(ENGINE_ROOT, 'EngineTest', 'EngineTest.uproject')
DEFAULT_FILTER = 'Editor.Python+System.Plugins.PythonScriptPlugin+Animation.MLDeformer'
HOST = {'Windows': 'Win64', 'Darwin': 'Mac', 'Linux': 'Linux'}[platform.system()]
# -SCCProvider=None: a provider saved in the project's Saved/Config would otherwise open test assets in that workspace.
COMMON = ['-unattended', '-nosplash', '-nop4', '-SCCProvider=None', '-nosound']
RSYNC_FILTER = os.path.join(ENGINE_ROOT, 'Engine', 'Build', 'Rsync', 'RsyncEngine.txt')
PYTHON_VERSIONS = os.path.join(HERE, 'PythonVersions.txt')


def editor(cmd):
	b = os.path.join(ENGINE_ROOT, 'Engine', 'Binaries', HOST)
	if HOST == 'Win64':
		return os.path.join(b, 'UnrealEditor-Cmd.exe' if cmd else 'UnrealEditor.exe')
	if HOST == 'Mac':
		return os.path.join(b, 'UnrealEditor.app', 'Contents', 'MacOS', 'UnrealEditor')
	return os.path.join(b, 'UnrealEditor')


def crash_folders(project):
	dirs = [os.path.join(os.path.dirname(project), 'Saved', 'Crashes'), os.path.join(ENGINE_ROOT, 'Engine', 'Saved', 'Crashes')]
	return {os.path.join(d, n) for d in dirs if os.path.isdir(d) for n in os.listdir(d)}


def run(cmd, log, timeout):
	start = time.time()
	with open(log, 'w', encoding='utf-8', errors='replace') as f:
		f.write(' '.join(cmd) + '\n\n')
		f.flush()
		try:
			rc = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, timeout=timeout).returncode
		except subprocess.TimeoutExpired:
			rc = 'timeout'
	return rc, round(time.time() - start, 1)


def read(path):
	if not os.path.exists(path):
		return ''
	with open(path, encoding='utf-8', errors='replace') as f:
		return f.read()


def editor_log_problems(text, rc, new_crashes, clean_end='LogExit: Exiting.'):
	"""The pass criteria every editor step shares. clean_end: the line a clean shutdown logs (-TestExit ends the
	editor with a forced RequestExit, which logs its own line instead of LogExit: Exiting.)."""
	problems = []
	if rc != 0:
		problems.append('exit code %s' % rc)
	errors = [l.strip() for l in text.splitlines() if 'LogPython: Error' in l]
	if errors:
		problems.append('%d LogPython: Error lines, first: %s' % (len(errors), errors[0][:300]))
	if clean_end not in text:
		problems.append('no clean shutdown (%s missing)' % clean_end)
	if new_crashes:
		problems.append('new crash folders: %s' % sorted(os.path.basename(c) for c in new_crashes))
	return problems


def step_smoke(a):
	log = os.path.join(a.out, 'smoke.log')
	before = crash_folders(a.project)
	rc, secs = run([editor(True), a.project, '-run=pythonscript', '-script=' + SMOKE_SCRIPT, '-nullrhi', '-stdout',
	                '-abslog=' + log] + COMMON, os.path.join(a.out, 'smoke.stdout.txt'), 1800)
	text = read(log)
	problems = editor_log_problems(text, rc, crash_folders(a.project) - before)
	if 'SMOKE RESULT OK' not in text:
		problems.append('no "SMOKE RESULT OK" line (the script failed or did not run)')
	python = next(((l.split('SMOKE python', 1)[1].split() or [None])[0] for l in text.splitlines() if 'SMOKE python' in l), None)
	return {'step': 'smoke', 'ok': not problems, 'seconds': secs, 'exit': rc, 'python': python, 'problems': problems,
	        'log': log}


def python_dir(plat):
	"""The folder under Python3 holding the Python PythonVersions.txt selects for plat ('' for the unversioned one)."""
	values = {}
	for line in read(PYTHON_VERSIONS).splitlines():
		line = line.strip()
		if line and not line.startswith('#') and '=' in line:
			key, value = line.split('=', 1)
			values[key] = value
	version = values.get('DEFAULT_%s' % plat) or values.get('DEFAULT')
	folder = values.get('DIR_%s' % version, '.')
	return '' if folder == '.' else folder


def engine_python():
	folder = os.path.join(ENGINE_ROOT, 'Engine', 'Binaries', 'ThirdParty', 'Python3', python_dir(HOST), HOST)
	return os.path.join(folder, 'python.exe') if HOST == 'Win64' else os.path.join(folder, 'bin', 'python3')


# Stdlib modules removed since 3.11 (PEP 594/632).
REMOVED_MODULES = {
	'distutils': '3.12', 'imp': '3.12', 'asynchat': '3.12', 'asyncore': '3.12', 'smtpd': '3.12',
	'aifc': '3.13', 'audioop': '3.13', 'cgi': '3.13', 'cgitb': '3.13', 'chunk': '3.13', 'crypt': '3.13',
	'imghdr': '3.13', 'mailcap': '3.13', 'msilib': '3.13', 'nis': '3.13', 'nntplib': '3.13', 'ossaudiodev': '3.13',
	'pipes': '3.13', 'sndhdr': '3.13', 'spwd': '3.13', 'sunau': '3.13', 'telnetlib': '3.13', 'uu': '3.13',
	'xdrlib': '3.13', 'lib2to3': '3.13',
}
# Not walked: build output, sources, and vendored packages (their folders are still import roots).
PYCONTENT_PRUNE = {'Binaries', 'Intermediate', 'Saved', 'Source', 'DerivedDataCache', 'Shaders', 'Config', 'Docs',
                   'Extras', 'ThirdParty', 'Build', '.git', '.lore', 'Lib'}
PYCONTENT_SKIP = {'site-packages', 'venv', '.venv', '__pycache__', 'node_modules'}
# Imported for the attribute check only if not in here (importing them has side effects). Names that differ per
# platform are not listed: StdlibPlatforms checks them against every platform's Python.
STDLIB_NO_ATTR_CHECK = {'antigravity', 'this', 'idlelib', 'tkinter', 'turtle', 'turtledemo', '__main__'}
# The editor platforms whose Python a stdlib name is checked against (WinArm64 has Win64's stdlib).
STDLIB_PLATFORMS = ('Win64', 'Mac', 'Linux')


# What identifies each platform's Python to code that checks it: sys.platform and os.name (the os module's own C
# module is the one os.name names: nt or posix).
PLATFORM_IDENTITY = {'Win64': ('win32', 'nt'), 'Mac': ('darwin', 'posix'), 'Linux': ('linux', 'posix')}


class StdlibPlatforms:
	"""Which stdlib modules and module-level names each platform's Python has, read from the engine's Python trees
	without running them: the stdlib sources (names bound at module level, following module-level if/try the way that
	platform's Python would: sys.platform, os.name, sys.builtin_module_names and whether an import succeeds there), the
	extension modules (lib-dynload, DLLs) and, for modules built into the interpreter, the core library. A name a C
	module defines is found as a string in its binary. Answers True, False or None (can't tell). The worker reads the
	host's tree the same way and trusts an answer only where the host's reading matches what the host's Python imports."""

	def __init__(self, version):
		self.trees = {}
		for plat in STDLIB_PLATFORMS:
			if default_python_version(plat) != version:
				continue
			base = os.path.join(ENGINE_ROOT, 'Engine', 'Binaries', 'ThirdParty', 'Python3', python_dir(plat), plat)
			if plat.startswith('Win'):
				src, ext = os.path.join(base, 'Lib'), os.path.join(base, 'DLLs')
				core = [os.path.join(base, 'python%s.dll' % version.replace('.', ''))]
			else:
				src = os.path.join(base, 'lib', 'python' + version)
				ext = os.path.join(src, 'lib-dynload')
				core = [os.path.join(base, 'lib', 'libpython%s.%s' % (version, x)) for x in ('so.1.0', 'so', 'dylib')]
				core.append(os.path.join(base, 'libpython%s.dylib' % version))
			if os.path.isdir(src):
				core = next((c for c in core if os.path.exists(c)), None)
				exts = {}
				for n in (os.listdir(ext) if os.path.isdir(ext) else []):
					if n.endswith(('.so', '.pyd')):
						exts.setdefault(n.split('.')[0], os.path.join(ext, n))
				self.trees[plat] = (src, exts, core)
		self._bytes, self._found, self._names, self._memo = {}, {}, {}, {}

	def platforms(self):
		return sorted(self.trees)

	def _in_binary(self, path, name):
		if not path:
			return None
		key = (path, name)
		if key not in self._found:
			if path not in self._bytes:
				try:
					with open(path, 'rb') as f:
						self._bytes[path] = f.read()
				except OSError:
					self._bytes[path] = b''
			data, b = self._bytes[path], name.encode()
			self._found[key] = ((b'\0' + b + b'\0') in data or (b'.' + b + b'\0') in data) if data else None
		return self._found[key]

	def _builtin(self, plat, name):
		"""Whether the interpreter has name built in: True/False, or None when its core library carries no init
		function names to tell by (a Windows DLL)."""
		core = self.trees[plat][2]
		if name in ('nt', 'posix'):
			return PLATFORM_IDENTITY[plat][1] == name
		if not core or not (self._in_binary(core, 'PyInit_posix') or self._in_binary(core, '_PyInit_posix') or
		                    self._in_binary(core, 'PyInit_time') or self._in_binary(core, '_PyInit_time')):
			return None
		return bool(self._in_binary(core, 'PyInit_' + name) or self._in_binary(core, '_PyInit_' + name))

	def _module(self, plat, full):
		"""('py', file), ('ext', file), ('builtin', core library), ('builtin?', None) when that can't be told, or None."""
		src, exts, core = self.trees[plat]
		p = os.path.join(src, *full.split('.'))
		if os.path.exists(os.path.join(p, '__init__.py')):
			return 'py', os.path.join(p, '__init__.py')
		if os.path.exists(p + '.py'):
			return 'py', p + '.py'
		if '.' not in full:
			if full in exts:
				return 'ext', exts[full]
			b = self._builtin(plat, full)
			if b:
				return 'builtin', core
			if b is None:
				return 'builtin?', None
		return None

	def has_module(self, plat, full):
		key = ('module', plat, full)
		if key not in self._memo:
			self._memo[key] = None  # an import cycle reads as unknown
			self._memo[key] = self._has_module(plat, full)
		return self._memo[key]

	def _seen_module(self, plat, full):
		"""has_module, but None where reading the host's tree doesn't find a module the host's Python has (sys, builtins:
		modules with no file or init function to see), since that reading can't be trusted on any platform. On Windows
		the host's reading of such a module is None (python3XX.dll carries no init function names), not False."""
		answer = self.has_module(plat, full)
		if answer is False and HOST in self.trees and self.has_module(HOST, full) is not True:
			key = ('host-has', full)
			if key not in self._memo:
				import importlib.util
				try:
					self._memo[key] = importlib.util.find_spec(full) is not None
				except Exception:
					self._memo[key] = False
			if self._memo[key]:
				return None
		return answer

	def _has_module(self, plat, full):
		kind = self._module(plat, full)
		if kind and kind[0] == 'py':
			# The file is there on every platform (CPython ships asyncio/windows_events.py everywhere); it imports only
			# if the stdlib modules it imports unconditionally at module level do.
			answers = [self._seen_module(plat, m) for m in self._bound(plat, kind[1])[3]
			           if m.split('.')[0] in sys.stdlib_module_names and m != full]
			return False if False in answers else (None if None in answers else True)
		if kind:
			return None if kind[0] == 'builtin?' else True
		parent = full.rpartition('.')[0]
		if parent:
			kind = self._module(plat, parent)
			# A Python package without the submodule's file doesn't have it; a C parent can't be told.
			return False if kind and kind[0] == 'py' else (None if kind else False)
		return False

	def _value(self, node, env, plat):
		"""A module-level expression's value for plat's Python: a str, a bool, a tuple of str, or None (unknown)."""
		import ast
		sysplat, osname = PLATFORM_IDENTITY[plat]
		if isinstance(node, ast.Constant) and isinstance(node.value, (str, bool)):
			return node.value
		if isinstance(node, (ast.Tuple, ast.List, ast.Set)):
			vals = [self._value(e, env, plat) for e in node.elts]
			return tuple(vals) if all(isinstance(v, str) for v in vals) else None
		if isinstance(node, ast.Name):
			return env.get(node.id)
		if isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name):
			mod = env.get(('module', node.value.id), node.value.id.lstrip('_'))
			if (mod, node.attr) == ('sys', 'platform'):
				return sysplat
			if (mod, node.attr) == ('os', 'name'):
				return osname
			if (mod, node.attr) == ('sys', 'builtin_module_names'):
				return ('builtins',)
		if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and node.func.attr == 'startswith' and \
		        len(node.args) == 1:
			base, arg = self._value(node.func.value, env, plat), self._value(node.args[0], env, plat)
			if isinstance(base, str) and isinstance(arg, (str, tuple)):
				return base.startswith(arg)
		if isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute) and node.func.attr == 'system' and \
		        isinstance(node.func.value, ast.Name) and node.func.value.id.lstrip('_') == 'platform':
			return {'Win64': 'Windows', 'Mac': 'Darwin', 'Linux': 'Linux'}[plat]
		if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
			v = self._value(node.operand, env, plat)
			return (not v) if isinstance(v, bool) else None
		if isinstance(node, ast.BoolOp):
			vals = [self._value(v, env, plat) for v in node.values]
			if isinstance(node.op, ast.And):
				return False if False in vals else (True if all(v is True for v in vals) else None)
			return True if True in vals else (False if all(v is False for v in vals) else None)
		if isinstance(node, ast.Compare) and len(node.ops) == 1:
			left, right, op = node.left, node.comparators[0], node.ops[0]
			if isinstance(op, (ast.In, ast.NotIn)) and self._value(right, env, plat) == ('builtins',):
				name = self._value(left, env, plat)
				found = self._builtin(plat, name) if isinstance(name, str) else None
				return None if found is None else (found if isinstance(op, ast.In) else not found)
			a, b = self._value(left, env, plat), self._value(right, env, plat)
			if not isinstance(a, (str, bool)) or b is None:
				return None
			if isinstance(op, ast.Eq):
				return a == b
			if isinstance(op, ast.NotEq):
				return a != b
			if isinstance(op, (ast.In, ast.NotIn)) and isinstance(b, (str, tuple)):
				return (a in b) if isinstance(op, ast.In) else (a not in b)
		return None

	def _bound(self, plat, path):
		"""Names a Python module binds at module level on plat, the modules it star-imports from there, and whether it
		binds names we can't see (module __getattr__, globals().update(...))."""
		key = (plat, path)
		if key in self._names:
			return self._names[key]
		import ast
		try:
			with open(path, 'rb') as f:
				tree = ast.parse(f.read())
		except Exception:
			self._names[key] = (set(), [], True, [])
			return self._names[key]
		package = os.path.relpath(os.path.dirname(path), self.trees[plat][0]).replace(os.sep, '.')
		names, stars, state, requires = set(), [], {'dynamic': False}, []
		env = {}

		def imports_ok(body):
			"""Whether the imports at the top of a try body succeed on plat: True/False/None."""
			answers = []
			for n in body:
				if isinstance(n, ast.Import):
					answers += [self.has_module(plat, a.name) for a in n.names]
				elif isinstance(n, ast.ImportFrom) and not n.level and n.module:
					answers.append(self.has_module(plat, n.module))
				else:
					break
			return False if False in answers else (True if answers and all(answers) else None)

		def either(*branches, required=True):
			"""Walks branches we can't choose between: each on its own copy of env, keeping the values they agree on;
			their imports aren't unconditional."""
			before, results = dict(env), []
			for branch in branches:
				env.clear()
				env.update(before)
				walk(branch, required)
				results.append(dict(env))
			env.clear()
			for k in set().union(*results):
				vals = {repr(r.get(k)) for r in results}
				env[k] = results[0].get(k) if len(vals) == 1 else None

		def walk(body, required=True):
			for n in body:
				if isinstance(n, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
					names.add(n.name)
					state['dynamic'] = state['dynamic'] or n.name == '__getattr__'
				elif isinstance(n, (ast.Assign, ast.AugAssign, ast.AnnAssign)):
					targets = n.targets if isinstance(n, ast.Assign) else [n.target]
					for t in targets:
						names.update(x.id for x in ast.walk(t) if isinstance(x, ast.Name))
					if isinstance(n, ast.Assign) and len(targets) == 1 and isinstance(targets[0], ast.Name):
						env[targets[0].id] = self._value(n.value, env, plat)
				elif isinstance(n, ast.Import):
					for a in n.names:
						names.add((a.asname or a.name).split('.')[0])
						if a.asname:
							env[('module', a.asname)] = a.name
						if required:
							requires.append(a.name)
				elif isinstance(n, ast.ImportFrom):
					for a in n.names:
						if a.name == '*':
							if n.level:
								base = package.split('.') if package not in ('.', '') else []
								base = base[:len(base) - n.level + 1]
								stars.append('.'.join(base + ([n.module] if n.module else [])))
							else:
								stars.append(n.module)
						else:
							names.add(a.asname or a.name)
					if required and not n.level and n.module:
						requires.append(n.module)
				elif isinstance(n, ast.If):
					v = self._value(n.test, env, plat)
					if v is True:
						walk(n.body, required)
					elif v is False:
						walk(n.orelse, required)
					else:
						either(n.body, n.orelse, required=False)
				elif isinstance(n, ast.Try) or type(n).__name__ == 'TryStar':
					ok = imports_ok(n.body)
					for h in n.handlers:
						if h.name:
							names.add(h.name)
					if ok is True:
						walk(n.body + n.orelse, False)
					elif ok is False:
						for h in n.handlers:
							walk(h.body, required)
					else:
						either(n.body + n.orelse, *[h.body for h in n.handlers], required=False)
					walk(n.finalbody, required)
				elif isinstance(n, (ast.With, ast.For, ast.While)):
					if isinstance(n, ast.For):
						names.update(x.id for x in ast.walk(n.target) if isinstance(x, ast.Name))
					walk(n.body, False)
					walk(getattr(n, 'orelse', []), False)
				elif isinstance(n, ast.Expr) and isinstance(n.value, ast.Call):
					dump = ast.dump(n.value)
					state['dynamic'] = state['dynamic'] or any("id='%s'" % f in dump for f in ('globals', 'locals', 'vars'))
		walk(tree.body)
		self._names[key] = (names, stars, state['dynamic'], requires)
		return self._names[key]

	def defines(self, plat, full, name, _seen=None):
		key = (plat, full, name)
		if _seen is None and key in self._memo:
			return self._memo[key]
		kind = self._module(plat, full)
		present = self.has_module(plat, full)
		if not kind or present is False:
			result = False if present is False else None
		elif kind[0] == 'builtin?':
			result = None
		elif self.has_module(plat, full + '.' + name):
			result = True
		elif kind[0] != 'py':
			result = self._in_binary(kind[1], name)
		else:
			names, stars, dynamic, _ = self._bound(plat, kind[1])
			if name in names:
				result = True
			else:
				seen = _seen if _seen is not None else {full}
				answers = []
				for star in stars:
					if star and star not in seen:
						seen.add(star)
						answers.append(self.defines(plat, star, name, seen))
				result = True if True in answers else (None if dynamic or None in answers else False)
		if _seen is None:
			self._memo[key] = result
		return result


def python_content_roots(base):
	"""Every Content/Python folder under base (plugins nested at any depth), without walking into Content."""
	roots = []
	for d, subdirs, _ in os.walk(base):
		if os.path.basename(d) == 'Content':
			if os.path.isdir(os.path.join(d, 'Python')):
				roots.append(os.path.join(d, 'Python'))
			subdirs[:] = []
			continue
		subdirs[:] = [s for s in subdirs if s not in PYCONTENT_PRUNE and not s.startswith('.')]
	return roots


def engine_rel(path):
	"""path relative to the workspace root, or absolute when it's elsewhere (another drive)."""
	try:
		rel = os.path.relpath(path, ENGINE_ROOT)
	except ValueError:
		rel = os.path.abspath(path)
	return (os.path.abspath(path) if rel.startswith('..') else rel).replace('\\', '/')


def pycontent_worker(out_json, bases):
	"""Runs under the engine's Python: compiles every .py under each Content/Python root and checks its imports."""
	import ast
	import importlib
	import importlib.util
	import warnings
	roots = sorted({r for b in bases for r in python_content_roots(b)})
	provided = set()  # top-level names some root (or a site-packages folder in one) provides
	# Per root, every module file by name: scripts often sys.path.append a folder of their own root.
	in_root = {}
	for r in roots:
		stems = in_root[r] = {}
		for d, subdirs, files in os.walk(r):
			if os.path.basename(d) == 'site-packages' or d == r:
				provided.update(os.path.splitext(n)[0].split('.')[0] for n in files if n.endswith(('.py', '.pyd', '.so')))
				provided.update(n for n in subdirs if n not in PYCONTENT_SKIP)
			for n in files:
				if n.endswith('.py') and n != '__init__.py':
					stems.setdefault(n[:-3], engine_rel(os.path.join(d, n)))
			for n in subdirs:
				if os.path.exists(os.path.join(d, n, '__init__.py')):
					stems.setdefault(n, engine_rel(os.path.join(d, n, '__init__.py')))
			subdirs[:] = [s for s in subdirs if s not in ('__pycache__', 'node_modules')]
	file_root = {}  # rel path -> its root
	stdlib = set(sys.stdlib_module_names)  # every platform's stdlib module names, whichever platform runs this
	found_cache, module_cache = {}, {}
	trees = StdlibPlatforms('%d.%d' % sys.version_info[:2])

	def on_platforms(full, name, here):
		"""{platform: True/False/None} for a stdlib module (name None), or a name in it, on the other platforms' Python.
		All None when reading the host's own tree doesn't give what the host imports (here): then the module or name
		comes from somewhere the reader can't see (a sys.modules alias, C code, globals()), on every platform."""
		answers = {p: (trees.has_module(p, full) if name is None else trees.defines(p, full, name)) for p in trees.platforms()}
		if HOST in answers and answers.pop(HOST) is not here:
			return {p: None for p in answers}
		answers.pop(HOST, None)
		return answers

	def platform_checked(parents):
		"""A use under a platform check (if sys.platform / os.name / platform.system() / hasattr, either branch) or a
		try that catches AttributeError or ImportError."""
		for p in parents:
			if isinstance(p, (ast.If, ast.IfExp, ast.While)):
				for n in ast.walk(p.test):
					if (isinstance(n, ast.Attribute) and isinstance(n.value, ast.Name) and
					        (n.attr == 'platform' and n.value.id.lstrip('_') == 'sys' or
					         n.attr == 'name' and n.value.id.lstrip('_') == 'os' or
					         n.attr == 'system' and n.value.id.lstrip('_') == 'platform')):
						return True
					if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) and n.func.id == 'hasattr':
						return True
			if isinstance(p, ast.Try) or type(p).__name__ == 'TryStar':
				for h in p.handlers:
					names = [h.type] if not isinstance(h.type, ast.Tuple) else h.type.elts
					if h.type is None or any(getattr(n, 'id', getattr(n, 'attr', '')) in (
					        'AttributeError', 'ImportError', 'ModuleNotFoundError', 'Exception', 'BaseException') for n in names):
						return True
		return False

	def platform_finding(add, node, parents, what, here, there, module=False):
		"""Reports a stdlib module or name that some platforms' Python has and others don't. Fails (at startup) only
		when it runs at import time with no platform check; otherwise it's for review."""
		have = sorted(p for p, v in there.items() if v) + ([HOST] if here else [])
		lack = sorted(p for p, v in there.items() if v is False) + ([] if here else [HOST])
		unknown = sorted(p for p, v in there.items() if v is None)
		if not have and unknown and module:
			# A stdlib module (sys.stdlib_module_names lists every platform's) that isn't here or in any tree we can
			# read is built into the Python we can't read (a Windows DLL hides its built-ins).
			have, unknown = unknown, []
		at_import = not any(isinstance(p, (ast.FunctionDef, ast.AsyncFunctionDef, ast.Lambda)) for p in parents)
		checked = platform_checked(parents)
		kind = 'platform-specific' if at_import and not checked and have and lack else 'platform-specific-review'
		why = [] if kind == 'platform-specific' else (['in a function'] if not at_import else []) + (['under a platform check'] if checked else [])
		detail = '%s: in the %s Python, not the %s one' % (what, '/'.join(sorted(have)) or '?', '/'.join(sorted(lack)) or '?')
		if unknown:
			detail += ' (%s: could not tell)' % '/'.join(unknown)
		if why:
			detail += ' [%s]' % ', '.join(why)
		add(kind, node.lineno, detail, what)

	def installed(name):
		if name not in found_cache:
			try:
				found_cache[name] = importlib.util.find_spec(name) is not None
			except Exception:
				found_cache[name] = False
		return found_cache[name]

	def stdlib_module(name):
		if name not in module_cache:
			try:
				module_cache[name] = importlib.import_module(name)
			except Exception:
				module_cache[name] = None
		return module_cache[name]

	def guarded(node, parents):
		for p in parents:
			if isinstance(p, ast.Try):
				for h in p.handlers:
					names = [h.type] if not isinstance(h.type, ast.Tuple) else h.type.elts
					if h.type is None or any(getattr(n, 'id', getattr(n, 'attr', '')) in ('ImportError', 'ModuleNotFoundError', 'Exception', 'BaseException') for n in names):
						return True
		return False

	def plugin_info(root):
		plugin = os.path.dirname(os.path.dirname(root))
		for n in os.listdir(plugin):
			if n.endswith('.uplugin'):
				try:
					with open(os.path.join(plugin, n), encoding='utf-8-sig') as f:
						d = json.load(f)
				except Exception:
					d = {}
				reqs = set()
				for entry in d.get('PythonRequirements', []) or []:
					for r in entry.get('Requirements', []) or []:
						reqs.add(r.split(';')[0].split('=')[0].split('<')[0].split('>')[0].split('[')[0].strip().lower().replace('-', '_'))
				return os.path.splitext(n)[0], bool(d.get('EnabledByDefault')), reqs
		return engine_rel(plugin), None, set()

	findings, files = [], 0
	modules = {}  # dotted name on sys.path -> rel path (first root wins, as on sys.path)
	module_imports = {}  # rel path -> [(dotted names it may run at import time)]
	for r in roots:
		plugin, enabled, reqs = plugin_info(r)
		for d, subdirs, names in os.walk(r):
			subdirs[:] = [s for s in subdirs if s not in PYCONTENT_SKIP and s != 'Lib' and
			              not os.path.exists(os.path.join(d, s, 'pyvenv.cfg'))]
			for n in names:
				if not n.endswith('.py'):
					continue
				path = os.path.join(d, n)
				rel = engine_rel(path)
				files += 1
				parts = os.path.relpath(path, r).replace('\\', '/')[:-3].split('/')
				is_package = parts[-1] == '__init__'
				if is_package:
					parts = parts[:-1]
				modname = '.'.join(parts)
				if modname:
					modules.setdefault(modname, rel)
				package = parts if is_package else parts[:-1]
				runs = module_imports.setdefault(rel, [])
				file_root[rel] = r

				def add(kind, line, detail, module=None):
					findings.append({'file': rel, 'line': line, 'kind': kind, 'module': module, 'detail': detail,
					                 'plugin': plugin, 'enabled_by_default': enabled})
				with open(path, 'rb') as f:
					src = f.read()
				with warnings.catch_warnings(record=True) as caught:
					warnings.simplefilter('always')
					try:
						compile(src, path, 'exec', dont_inherit=True)
						tree = ast.parse(src, path)
					except SyntaxError as e:
						add('syntax', e.lineno, str(e.msg))
						continue
					except Exception as e:
						add('syntax', None, '%s: %s' % (type(e).__name__, e))
						continue
				for w in caught:
					add('syntax-warning', getattr(w, 'lineno', None), str(w.message))
				# Modules beside the file in a package: Python 2 imported them by bare name, Python 3 only finds them that
				# way if the folder is on sys.path.
				beside = set()
				if os.path.normcase(d) != os.path.normcase(r) and os.path.exists(os.path.join(d, '__init__.py')):
					for x in os.listdir(d):
						if x.endswith('.py') and x != '__init__.py':
							beside.add(x[:-3])
						elif os.path.exists(os.path.join(d, x, '__init__.py')):
							beside.add(x)
				# Folders a script's own imports may come from: its folder and each one up to the root.
				local, p = set(), d
				while True:
					try:
						local.update(os.path.splitext(x)[0] for x in os.listdir(p))
					except OSError:
						pass
					if os.path.normcase(p) == os.path.normcase(r) or os.path.dirname(p) == p:
						break
					p = os.path.dirname(p)
				aliases = {}  # local name -> stdlib module, for the attribute check
				stack = [(tree, [])]
				while stack:
					node, parents = stack.pop()
					for child in ast.iter_child_nodes(node):
						stack.append((child, parents + [node]))
					mods = []
					if isinstance(node, ast.Import):
						mods = [(a.name, None, a.asname) for a in node.names]
					elif isinstance(node, ast.ImportFrom) and node.level == 0 and node.module:
						mods = [(node.module, [a.name for a in node.names], None)]
					if (isinstance(node, (ast.Import, ast.ImportFrom)) and
					        not any(isinstance(p, (ast.FunctionDef, ast.AsyncFunctionDef, ast.Lambda)) for p in parents)):
						# What importing this file runs: each package on the way down, and from-imported submodules.
						if isinstance(node, ast.ImportFrom) and node.level:
							base = package[:len(package) - node.level + 1] if node.level <= len(package) + 1 else []
							full = '.'.join(base + (node.module.split('.') if node.module else []))
						else:
							full = node.module if isinstance(node, ast.ImportFrom) else None
						targets = [a.name for a in node.names] if full is None else [full] + ['%s.%s' % (full, a.name) for a in node.names]
						for t in targets:
							bits = [b for b in t.split('.') if b]
							runs += ['.'.join(bits[:i + 1]) for i in range(len(bits))]
					for full, names_from, asname in mods:
						top = full.split('.')[0]
						if guarded(node, parents):
							continue
						if top in REMOVED_MODULES:
							add('removed-module', node.lineno, '%s was removed in Python %s' % (top, REMOVED_MODULES[top]), full)
							continue
						if top in stdlib:
							if top in STDLIB_NO_ATTR_CHECK:
								continue
							mod = stdlib_module(full)
							there = on_platforms(full, None, mod is not None)
							if mod is None:
								# sys.stdlib_module_names lists every platform's modules, so one that won't import here and
								# that some platform has, or can't be ruled out for, is that platform's.
								if any(v is not False for v in there.values()):
									platform_finding(add, node, parents, full, False, there, module=True)
								elif stdlib_module(top) is not None:
									add('missing-name', node.lineno, 'no module %s in this Python' % full, full)
								continue
							if False in there.values():
								platform_finding(add, node, parents, full, True, there)
							if names_from is None and asname is None and '.' not in full:
								aliases[top] = mod
							elif asname and names_from is None:
								aliases[asname] = mod
							for nm in names_from or []:
								if nm == '*':
									continue
								here = hasattr(mod, nm) or stdlib_module(full + '.' + nm) is not None
								there = on_platforms(full, nm, here)
								if (not here and any(v is not False for v in there.values())) or (here and False in there.values()):
									platform_finding(add, node, parents, '%s.%s' % (full, nm), here, there)
								elif not here:
									add('missing-name', node.lineno, 'cannot import %s from %s' % (nm, full), full)
							continue
						if top in ('unreal', '__future__') or top in provided:
							continue
						if top in beside and not installed(top):
							add('implicit-relative', node.lineno, 'import %s: a module beside this file; Python 3 needs '
							    '"from . import %s" or the full package path, unless the folder is on sys.path' % (top, top), top)
							continue
						if top in local or top in in_root[r] or installed(top):
							continue
						norm = top.lower().replace('-', '_')
						add('pip-requirement' if norm in reqs else 'unresolved', node.lineno, 'no module %s' % top, top)
				# A module name rebound anywhere in the file (a variable, argument or property) isn't checked.
				for node in ast.walk(tree):
					bound = None
					if isinstance(node, ast.Name) and not isinstance(node.ctx, ast.Load):
						bound = node.id
					elif isinstance(node, ast.arg):
						bound = node.arg
					elif isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
						bound = node.name
					aliases.pop(bound, None)
				# An attribute the file sets on a stdlib module itself (sys._cache = ...) isn't the stdlib's.
				assigned = {(n.value.id, n.attr) for n in ast.walk(tree) if isinstance(n, ast.Attribute) and
				            isinstance(n.value, ast.Name) and isinstance(n.ctx, (ast.Store, ast.Del))}
				assigned |= {(n.args[0].id, n.args[1].value) for n in ast.walk(tree) if isinstance(n, ast.Call) and
				             isinstance(n.func, ast.Name) and n.func.id == 'setattr' and len(n.args) >= 2 and
				             isinstance(n.args[0], ast.Name) and isinstance(n.args[1], ast.Constant)}
				stack = [(tree, [])] if aliases else []
				while stack:
					node, parents = stack.pop()
					for child in ast.iter_child_nodes(node):
						stack.append((child, parents + [node]))
					if not (isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name) and node.value.id in aliases
					        and isinstance(node.ctx, ast.Load)) or (node.value.id, node.attr) in assigned:
						continue
					mod = aliases[node.value.id]
					here = hasattr(mod, node.attr)
					there = on_platforms(mod.__name__, node.attr, here)
					if (not here and any(v is not False for v in there.values())) or (here and False in there.values()):
						platform_finding(add, node, parents, '%s.%s' % (mod.__name__, node.attr), here, there)
					elif not here:
						add('missing-name', node.lineno, '%s.%s does not exist in this Python' % (mod.__name__, node.attr),
						    mod.__name__)
	# Files editor startup runs: each root's init_unreal.py, the projects' StartupScripts, and what they import.
	entries = [engine_rel(os.path.join(r, 'init_unreal.py')) for r in roots
	           if os.path.exists(os.path.join(r, 'init_unreal.py'))]
	for b in bases:
		config = os.path.join(b, 'Config')
		for ini in (sorted(os.listdir(config)) if os.path.isdir(config) else []):
			if ini.endswith('.ini'):
				for line in read(os.path.join(config, ini)).splitlines():
					line = line.strip()
					if line.startswith(('+StartupScripts=', 'StartupScripts=')):
						script = line.split('=', 1)[1].strip().strip('"').replace('\\', '/')
						for r in roots:
							if os.path.exists(os.path.join(r, script)):
								entries.append(engine_rel(os.path.join(r, script)))
								break
	startup, todo = set(), list(entries)
	while todo:
		rel = todo.pop()
		if rel in startup:
			continue
		startup.add(rel)
		stems = in_root.get(file_root.get(rel), {})
		todo += [modules[m] if m in modules else stems[m] for m in module_imports.get(rel, []) if m in modules or m in stems]
	for f in findings:
		f['startup'] = f['file'] in startup
	with open(out_json, 'w', encoding='utf-8') as f:
		json.dump({'python': sys.version.split()[0], 'roots': len(roots), 'files': files, 'startup_files': len(startup),
		           'entries': len(entries), 'findings': findings}, f, indent=1)


PYCONTENT_FAIL = ('syntax', 'removed-module', 'missing-name', 'platform-specific')
PYCONTENT_FAIL_ANYWHERE = ('syntax', 'removed-module')  # fail in any file, not only the ones editor startup runs

# FortniteGame ships its editor's Python packages prebuilt, through p4, in this plugin (see the Collab Hub skill
# fn-python-dependencies-packaged). The editor runs a packaged copy instead of pip-installing the pin, so the tree must be
# rebuilt for every Python version FortniteGame moves to.
FN_PACKAGED = os.path.join(ENGINE_ROOT, 'FortniteGame', 'Plugins', 'PythonDependenciesPackaged')
PACKAGED_PLATFORMS = ('Win64', 'Mac', 'Linux')  # the platforms it's built for (no Arm64 editor on Win64 or Linux)

# Runs under the engine's Python: the import check of build_packaged.py (pip-install-hashes), folders most specific first.
PACKAGED_IMPORT_SCRIPT = r'''
import importlib, json, site, sys, traceback
paths, names = json.loads(sys.argv[1]), json.loads(sys.argv[2])
for p in paths:
	site.addsitedir(p)
failed = {}
for n in names:
	try:
		importlib.import_module(n)
	except BaseException as e:
		failed[n] = ''.join(traceback.format_exception_only(type(e), e)).strip()
print(json.dumps({'python': '%d.%d.%d' % sys.version_info[:3], 'failed': failed}))
'''


def default_python_version(plat):
	"""The major.minor PythonVersions.txt selects for plat."""
	values = dict(l.strip().split('=', 1) for l in read(PYTHON_VERSIONS).splitlines()
	              if l.strip() and not l.strip().startswith('#') and '=' in l)
	return values.get('DEFAULT_%s' % plat) or values.get('DEFAULT')


def packaged_folders(lib):
	"""{site-packages folder: (platform or None for every platform, major.minor or None for the default)} under lib."""
	found = {}
	for d, subdirs, _ in os.walk(lib):
		if os.path.basename(d) == 'site-packages':
			parts = os.path.relpath(d, lib).replace('\\', '/').split('/')[:-1]
			version = parts.pop(0) if parts and parts[0].replace('.', '').isdigit() else None
			found[d] = (parts[0] if parts else None, version)
			subdirs[:] = []
	return found


def dist_tags(dist_info):
	"""The (interpreter, abi) pairs of a .dist-info's WHEEL Tag lines."""
	tags = []
	for line in read(os.path.join(dist_info, 'WHEEL')).splitlines():
		if line.startswith('Tag:'):
			parts = line[4:].strip().split('-')
			if len(parts) >= 3:
				tags += [(interp, parts[1]) for interp in parts[0].split('.')]
	return tags


def tag_matches(tags, version):
	"""Whether a wheel's tags run on Python major.minor: pure (abi none, py*), stable ABI (abi3, cpXY up to it), or that
	exact version."""
	want = int(version.replace('.', ''))
	for interp, abi in tags:
		digits = interp[2:]
		if abi == 'none' and interp.startswith('py'):
			return True
		if not interp.startswith('cp') or not digits.isdigit():
			continue
		if abi == 'abi3' and int(digits) <= want:
			return True
		if int(digits) == want:
			return True
	return False


def top_level_names(sp, dist_info):
	"""What a package installs at the top level (top_level.txt, else RECORD), as build_packaged.py's _top_level reads it."""
	names = [n.strip() for n in read(os.path.join(dist_info, 'top_level.txt')).splitlines()]
	if any(names):
		# top_level.txt can name what the wheel doesn't install (google-auth 2.35.0 lists scripts and testing).
		entries = os.listdir(sp)
		return {n for n in names if n and n.isidentifier()
		        and (os.path.isdir(os.path.join(sp, n)) or any(e == n + '.py' or e.startswith(n + '.') and e.endswith(('.pyd', '.so'))
		                                                        for e in entries))}
	out = set()
	for row in read(os.path.join(dist_info, 'RECORD')).splitlines():
		first, _, rest = row.split(',')[0].partition('/')
		if not rest:
			stem, dot, ext = first.partition('.')
			if dot and (ext == 'py' or ext.endswith(('pyd', 'so'))) and stem.isidentifier():
				out.add(stem)
		elif first.isidentifier() and first != '__pycache__':
			out.add(first)
	return out


def step_packaged(a):
	"""FortniteGame's PythonDependenciesPackaged: every package was built for the Python its platform runs, and the host's
	packages import with the engine's Python. No editor."""
	start = time.time()
	lib = os.path.join(FN_PACKAGED, 'Content', 'Python', 'Lib')
	res = {'step': 'packaged', 'seconds': 0, 'exit': None}
	if not os.path.isdir(lib):
		res.update(ok=True, problems=[], note='no FortniteGame PythonDependenciesPackaged here; nothing to check')
		return res
	lines, problems, mismatched, hosts_dirs = [], [], 0, []
	host_arch = 'Arm64' if platform.machine().lower() in ('arm64', 'aarch64') else 'X64'
	folders = packaged_folders(lib)
	for sp, (plat, version) in sorted(folders.items()):
		rel = engine_rel(sp)
		plats = [plat] if plat else list(PACKAGED_PLATFORMS)
		wants = sorted({version or default_python_version(p) for p in plats})
		bad = []
		for d in sorted(os.listdir(sp)):
			if d.endswith('.dist-info'):
				tags = dist_tags(os.path.join(sp, d))
				if tags and not all(tag_matches(tags, w) for w in wants):
					bad.append('%s (%s)' % (d[:-len('.dist-info')], ', '.join(sorted({'%s-%s' % t for t in tags}))))
		lines.append('== %s: for Python %s, %d package(s) built for another Python%s'
		             % (rel, '/'.join(wants), len(bad), ' FAIL' if bad else ''))
		lines += ['  ' + b for b in bad]
		mismatched += len(bad)
		if plat in (None, HOST) and (version in (None, default_python_version(HOST))):
			arch = os.path.basename(os.path.dirname(sp))
			if arch in ('X64', 'Arm64') and arch != host_arch:
				continue
			hosts_dirs.append(sp)
	if mismatched:
		problems.append('%d package(s) built for another Python version: rebuild the tree (fn-python-dependencies-packaged)'
		                % mismatched)
	synced = {p for p, _ in folders.values() if p}
	not_synced = [p for p in PACKAGED_PLATFORMS if p not in synced]
	if not_synced:
		lines.append('Not checked (no Lib/<Platform> folder synced here): %s' % ', '.join(not_synced))

	# Import check, as the editor on this host sees the tree: most specific folder first (PyUtil::GetSitePackageSubdirs).
	order = lambda sp: -len(os.path.relpath(sp, lib).split(os.sep))
	hosts_dirs.sort(key=order)
	names = sorted({n for sp in hosts_dirs for d in os.listdir(sp) if d.endswith('.dist-info')
	                for n in top_level_names(sp, os.path.join(sp, d))})
	python = engine_python()
	log = os.path.join(a.out, 'packaged.log')
	if not os.path.exists(python):
		problems.append('no engine Python at %s' % python)
	elif names:
		env = {k: os.environ[k] for k in ('SYSTEMROOT', 'WINDIR', 'PATH', 'TEMP', 'TMP', 'HOME', 'USERPROFILE', 'LANG')
		       if k in os.environ}
		env['PYTHONDONTWRITEBYTECODE'] = '1'
		cmd = [python, '-I', '-B', '-c', PACKAGED_IMPORT_SCRIPT, json.dumps(hosts_dirs), json.dumps(names)]
		with open(log, 'w', encoding='utf-8', errors='replace') as f:
			try:
				r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=f, text=True, timeout=1800, env=env)
				out, res['exit'] = r.stdout, r.returncode
			except subprocess.TimeoutExpired:
				out, res['exit'] = '', 'timeout'
			f.write(out)
		data = json.loads(out.strip().splitlines()[-1]) if out.strip() else None
		if not data:
			problems.append('the import check did not run (see packaged.log)')
		else:
			failed = data['failed']
			res['python'] = data['python']
			lines.append('== Import check, %s with Python %s: %d of %d top-level names failed%s'
			             % (HOST, data['python'], len(failed), len(names), ' FAIL' if failed else ''))
			lines += ['  %s: %s' % (n, e.splitlines()[0][:300]) for n, e in sorted(failed.items())]
			if failed:
				problems.append('%d of %d packaged names fail to import on %s (first: %s)'
				                % (len(failed), len(names), HOST, sorted(failed)[0]))
	report = os.path.join(a.out, 'packaged.txt')
	with open(report, 'w', encoding='utf-8') as f:
		f.write('\n'.join(lines) + '\n')
	res.update(ok=not problems, problems=problems, seconds=round(time.time() - start, 1), report=report,
	           folders=len(folders), imported=len(names))
	return res


def step_pycontent(a):
	"""Checks every plugin's Content/Python with the engine's Python, enabled or not. No editor."""
	start = time.time()
	python = engine_python()
	if not os.path.exists(python):
		return {'step': 'pycontent', 'ok': False, 'seconds': 0, 'exit': None, 'problems': ['no engine Python at %s' % python]}
	bases = [os.path.join(ENGINE_ROOT, 'Engine')] + [os.path.dirname(p) for p in project_files()]
	out = os.path.join(a.out, 'pycontent.json')
	rc, _ = run([python, '-I', '-B', os.path.abspath(__file__), '--pycontent-worker', out] + bases,
	            os.path.join(a.out, 'pycontent.log'), 1800)
	data = json.loads(read(out)) if rc == 0 and os.path.exists(out) else {}
	if not data:
		return {'step': 'pycontent', 'ok': False, 'seconds': round(time.time() - start, 1), 'exit': rc,
		        'problems': ['the check did not run (see pycontent.log)'], 'log': os.path.join(a.out, 'pycontent.log')}
	counts = {}
	for f in data['findings']:
		key = f['kind'] + (' at startup' if f['startup'] and f['kind'] in PYCONTENT_FAIL else '')
		counts[key] = counts.get(key, 0) + 1
	lines = ['Python %s, %d Content/Python folders, %d files; %d startup scripts run %d files'
	         % (data['python'], data['roots'], data['files'], data['entries'], data['startup_files']),
	         'Fails: syntax and removed-module in any file; missing-name and platform-specific (a stdlib module or name '
	         'only some platforms have, at import time with no platform check) in a file editor startup runs '
	         '(init_unreal.py, StartupScripts and what they import at module level). The rest is listed for review.', '']
	sections = [(k + ' at startup', lambda f, k=k: f['kind'] == k and f['startup'], True) for k in PYCONTENT_FAIL]
	sections += [(k, lambda f, k=k: f['kind'] == k and not f['startup'], k in PYCONTENT_FAIL_ANYWHERE) for k in PYCONTENT_FAIL]
	sections += [(k, lambda f, k=k: f['kind'] == k, False)
	             for k in ('platform-specific-review', 'implicit-relative', 'pip-requirement', 'unresolved', 'syntax-warning')]
	for title, match, fails in sections:
		group = sorted((f for f in data['findings'] if match(f)), key=lambda f: (f['file'], f['line'] or 0))
		if group:
			lines.append('== %s (%d)%s' % (title, len(group), ' FAIL' if fails else ''))
			lines += ['%s:%s  [%s%s]  %s' % (f['file'], f['line'], f['plugin'], ', on by default' if f['enabled_by_default'] else '',
			                                 f['detail']) for f in group]
			lines.append('')
	report = os.path.join(a.out, 'pycontent.txt')
	with open(report, 'w', encoding='utf-8') as f:
		f.write('\n'.join(lines))
	problems = ['%d %s at startup' % (counts[k + ' at startup'], k) for k in PYCONTENT_FAIL if counts.get(k + ' at startup')]
	problems += ['%d %s (not at startup)' % (counts[k], k) for k in PYCONTENT_FAIL_ANYWHERE if counts.get(k)]
	return {'step': 'pycontent', 'ok': not problems, 'seconds': round(time.time() - start, 1), 'exit': rc,
	        'problems': problems, 'python': data['python'], 'counts': counts, 'files': data['files'], 'report': report}


def project_files():
	"""The .uproject files one folder below the workspace root."""
	found = []
	for n in sorted(os.listdir(ENGINE_ROOT)):
		d = os.path.join(ENGINE_ROOT, n)
		if os.path.isdir(d) and n != 'Engine':
			try:
				found += [os.path.join(d, p) for p in os.listdir(d) if p.endswith('.uproject')]
			except OSError:
				pass
	return found


def step_rsync(a):
	"""Dry-runs RsyncEngine.txt over stand-in files; every file in sent must be in rsync's transfer list."""
	start = time.time()
	if HOST == 'Win64':
		rsync = os.path.join(ENGINE_ROOT, 'Engine', 'Extras', 'ThirdPartyNotUE', 'cwrsync', 'bin', 'rsync.exe')
		path = lambda p: '/cygdrive/%s%s' % (p[0].lower(), p[2:].replace('\\', '/'))
	else:
		rsync = shutil.which('rsync') or ''
		path = lambda p: p
	if not os.path.exists(rsync):
		return {'step': 'rsync', 'ok': False, 'seconds': 0, 'exit': None, 'problems': ['no rsync (%s)' % (rsync or 'not on PATH')]}
	mac_include = '/'.join(p for p in ('Source/ThirdParty/Python3', python_dir('Mac'), 'Mac/include/Python.h') if p)
	sent = ['Source/ThirdParty/Python3/PythonVersions.txt', 'Source/ThirdParty/Python3/Python3.Build.cs',
	        'Source/ThirdParty/Boost/Boost.Build.cs', mac_include]
	others = ['Source/ThirdParty/Python3/PythonVersions.bat', 'Source/ThirdParty/Python3/python_versions.sh',
	          'Source/ThirdParty/Python3/README.txt', 'Source/ThirdParty/Boost/notes.txt']
	scratch = tempfile.mkdtemp(prefix='rsync-', dir=a.out)
	try:
		src = os.path.join(scratch, 'src')
		for rel in sent + others:
			os.makedirs(os.path.dirname(os.path.join(src, rel)), exist_ok=True)
			open(os.path.join(src, rel), 'w').close()
		cmd = [rsync, '-n', '-r', '-v', '--filter=merge ' + path(RSYNC_FILTER), path(src) + '/', path(os.path.join(scratch, 'dst')) + '/']
		rc, _ = run(cmd, os.path.join(a.out, 'rsync.log'), 300)
	finally:
		shutil.rmtree(scratch, ignore_errors=True)
	listed = {l.strip() for l in read(os.path.join(a.out, 'rsync.log')).splitlines()}
	missing = [rel for rel in sent if rel not in listed]
	problems = ([] if rc == 0 else ['exit code %s' % rc]) + ['not sent: %s' % rel for rel in missing]
	return {'step': 'rsync', 'ok': not problems, 'seconds': round(time.time() - start, 1), 'exit': rc, 'problems': problems,
	        'log': os.path.join(a.out, 'rsync.log')}


def run_plugin_tests(a, name, project, project_arg, make_args):
	run_all = os.path.join(a.plugin_tests or '', 'run_all.py')
	if not a.plugin_tests or not os.path.exists(run_all) or not project:
		return {'step': name, 'ok': False, 'seconds': 0, 'exit': None,
		        'problems': ['not run: needs --plugin-tests (the plugin-smoke-scripts folder, with run_all.py) and '
		                     '%s (the project its make_project.py %s wrote)' % (project_arg, make_args)]}
	out = os.path.join(a.out, name)
	cmd = [sys.executable, run_all, '--engine', ENGINE_ROOT, '--project', project, '--out', out, '--fresh']
	if a.expect_python:
		cmd += ['--expect-python', a.expect_python]
	rc, secs = run(cmd, os.path.join(a.out, name + '.log'), 3 * 3600)
	summary = read(os.path.join(out, 'summary.json'))
	data = json.loads(summary) if summary else {}
	problems = [] if rc == 0 else ['exit code %s' % rc]
	problems += ['%s: %s' % (s['step'], '; '.join(s.get('problems') or ['failed'])) for s in data.get('steps', []) if not s.get('ok')]
	if not data:
		problems.append('no summary.json (see %s.log)' % name)
	return {'step': name, 'ok': not problems, 'seconds': secs, 'exit': rc, 'problems': problems,
	        'steps': {s['step']: s.get('ok') for s in data.get('steps', [])}, 'summary': os.path.join(out, 'summary.json')}


def step_plugins(a):
	return run_plugin_tests(a, 'plugins', a.plugin_project, '--plugin-project', '--engine <engine root> --out <folder>')


def step_plugins_packaged(a):
	"""The plugin tests again in the editor configuration Fortnite runs: PythonFoundationPackages and the other Python
	plugins' pip install with FortniteGame's PythonDependenciesPackaged enabled. Their packages must come from the
	packaged tree (the pip install leaves them alone) and work."""
	if not os.path.isdir(FN_PACKAGED):
		return {'step': 'plugins_packaged', 'ok': True, 'seconds': 0, 'exit': None, 'problems': [],
		        'note': 'no FortniteGame PythonDependenciesPackaged here; nothing to run'}
	return run_plugin_tests(a, 'plugins_packaged', a.plugin_project_packaged, '--plugin-project-packaged',
	                        '--engine <engine root> --out <folder> --packaged')


def test_results(index_json):
	with open(index_json, encoding='utf-8-sig') as f:
		d = json.load(f)
	return {t['fullTestPath']: t['state'] for t in d.get('tests', [])}


def step_automation(a):
	report = os.path.join(a.out, 'automation')
	log = os.path.join(a.out, 'automation.log')
	before = crash_folders(a.project)
	cmd = [editor(False), a.project, '-ExecCmds=Automation RunTests %s' % a.filter, '-TestExit=Automation Test Queue Empty',
	       '-ReportExportPath=' + report, '-windowed', '-abslog=' + log] + COMMON + (['-nullrhi'] if a.nullrhi else [])
	rc, secs = run(cmd, os.path.join(a.out, 'automation.stdout.txt'), 4 * 3600)
	problems = editor_log_problems(read(log), rc, crash_folders(a.project) - before,
	                               clean_end='TestExit: Automation Test Queue Empty')
	index = os.path.join(report, 'index.json')
	res = {'step': 'automation', 'seconds': secs, 'exit': rc, 'log': log, 'report': index}
	if not os.path.exists(index):
		problems.append('no index.json in the report folder')
	else:
		tests = test_results(index)
		failed = sorted(t for t, s in tests.items() if s != 'Success')
		res.update(tests=len(tests), passed=len(tests) - len(failed), failed=failed)
		if failed:
			problems.append('%d of %d tests failed' % (len(failed), len(tests)))
		if a.baseline:
			base = test_results(a.baseline)
			res['missing'] = sorted(set(base) - set(tests))
			res['new'] = sorted(set(tests) - set(base))
			res['changed'] = sorted(t for t in set(base) & set(tests) if base[t] != tests[t])
			if res['missing'] or res['changed']:
				problems.append('against the baseline: %d missing, %d with a different result'
				                % (len(res['missing']), len(res['changed'])))
	res.update(ok=not problems, problems=problems)
	return res


def main():
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument('--level', choices=('smoke', 'full'), default='smoke')
	ap.add_argument('--out', required=True, help='results folder (outside the engine tree)')
	ap.add_argument('--project', default=DEFAULT_PROJECT, help='project for the smoke and automation steps (default EngineTest)')
	ap.add_argument('--steps', help='comma list from rsync,pycontent,packaged,smoke,plugins,plugins_packaged,automation '
	                                '(default: the level\'s)')
	ap.add_argument('--plugin-tests', help='folder with the plugin-smoke-scripts artifact\'s files (run_all.py)')
	ap.add_argument('--plugin-project', help='the project the plugin tests\' make_project.py wrote (PySmoke.uproject)')
	ap.add_argument('--plugin-project-packaged', help='FortniteGame only: the project make_project.py --packaged wrote '
	                                                  '(PySmokePackaged.uproject)')
	ap.add_argument('--expect-python', help='major.minor the plugins\' pip-install venv must run, e.g. 3.13')
	ap.add_argument('--filter', default=DEFAULT_FILTER, help='automation test filter (default %s)' % DEFAULT_FILTER)
	ap.add_argument('--nullrhi', action='store_true', help='run the automation step without a renderer')
	ap.add_argument('--baseline', help='an earlier automation run\'s index.json: missing tests and changed results fail')
	a = ap.parse_args()
	a.out, a.project = os.path.abspath(a.out), os.path.abspath(a.project)
	no_editor = ['rsync', 'pycontent', 'packaged']
	steps = a.steps.split(',') if a.steps else no_editor + (['smoke'] if a.level == 'smoke' else ['smoke', 'plugins', 'plugins_packaged', 'automation'])
	if set(steps) - set(no_editor):
		if not os.path.exists(editor(True)):
			print('error: no editor at %s: build UnrealEditor first' % editor(True), file=sys.stderr)
			return 2
		if not os.path.exists(a.project):
			print('error: no project at %s' % a.project, file=sys.stderr)
			return 2
	os.makedirs(a.out, exist_ok=True)
	funcs = {'rsync': step_rsync, 'pycontent': step_pycontent, 'packaged': step_packaged, 'smoke': step_smoke,
	         'plugins': step_plugins, 'plugins_packaged': step_plugins_packaged, 'automation': step_automation}
	results = []
	start = time.time()
	for s in steps:
		print('== %s' % s, flush=True)
		r = funcs[s](a)
		results.append(r)
		if s == 'smoke' and not r['ok'] and len(steps) > 1:
			print('smoke failed: the other steps need a working interpreter, so they were not run', flush=True)
			break
	summary = {'engine': ENGINE_ROOT, 'host': HOST, 'level': a.level, 'seconds': round(time.time() - start, 1),
	           'ok': all(r['ok'] for r in results) and len(results) == len(steps), 'steps': results}
	with open(os.path.join(a.out, 'summary.json'), 'w', encoding='utf-8') as f:
		json.dump(summary, f, indent=1)
	print('\n%-12s %-6s %8s  details' % ('step', 'result', 'time'))
	for r in results:
		detail = '; '.join(r['problems']) or ('python %s' % r['python'] if r.get('python') else
		                                     ('%s of %s passed' % (r['passed'], r['tests']) if 'tests' in r else ''))
		print('%-12s %-6s %7ss  %s' % (r['step'], 'PASS' if r['ok'] else 'FAIL', r['seconds'], detail))
	print('\nsummary: %s' % os.path.join(a.out, 'summary.json'))
	return 0 if summary['ok'] else 1


if __name__ == '__main__':
	if sys.argv[1:2] == ['--pycontent-worker']:
		sys.exit(pycontent_worker(sys.argv[2], sys.argv[3:]))
	sys.exit(main())
