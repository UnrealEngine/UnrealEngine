import pathlib, sys, re, os
from subprocess import PIPE, run

ECHO=0

FILE_PATH=pathlib.Path(__file__).parent.resolve()
BUILD_FOLDER=FILE_PATH.joinpath("..\\..\\..\\..\\..\\Binaries\\Win64\\").resolve()
EXE_REGEX_TARGET=r'VerseCLR.*\.exe'
EXE_FILES = [f for f in os.listdir(BUILD_FOLDER) if re.match(EXE_REGEX_TARGET, f)]
if EXE_FILES.__len__() < 1:
    print("Make sure to build VerseCLR")
    print(f"Search path: {BUILD_FOLDER}, regex: {EXE_REGEX_TARGET}")
    sys.exit(1)
BUILD_PATH=BUILD_FOLDER.joinpath(EXE_FILES[0]).resolve()
PROJECT_PATH=FILE_PATH.joinpath("VRCTest\VRCTest.vproject").resolve()
VERSEFILE_PATH=FILE_PATH.joinpath("VRCTest\VRCTest.verse").resolve()
DEFAULT_VPROJECT_ARGS="--nolog --open="+PROJECT_PATH.__str__()
DEFAULT_VERSEFILE_ARGS="--nolog --open="+VERSEFILE_PATH.__str__()

def out(command):
    if ECHO:
        print(command)
    result = run(command, stdout=PIPE, stderr=PIPE, universal_newlines=True, shell=True)
    return result.stdout

def declare_error(target, expected, output):
    print(f"{target} : FAILED: excpected: {expected} actual: {output}")
    global ERRORS
    ERRORS+=1

def declare_ok(target):
    print(f"{target} : OK")

def validate(target, expected, output):
    if (expected != output):
        declare_error(target, expected, output)
    else:
        declare_ok(target)

def run_batch_test(target, expected):
    output = out(f"{BUILD_PATH} {DEFAULT_VPROJECT_ARGS}  --target={target}").split()
    validate(target, expected, output)

def run_single_test(target, expected, astype = str, args = DEFAULT_VPROJECT_ARGS):
    output = out(f"{BUILD_PATH} {args} {target}").strip().replace('\n', '')
    if astype is str:
        validate(target, expected, astype(output))
    else:
        actual_value = output.split()
        if actual_value.__len__() > 0:
            validate(target, expected, astype(actual_value[0]))
        else:
            validate(target, expected, actual_value)

def run_target_test(args, expected, astype = str):
    run_single_test(f"--target={args}", expected, astype);

def report_exit_status():
    if ERRORS > 0:
        print("Tests FAILED")
    else:
        print("Tests PASSED")

global ERRORS
ERRORS=0

print(f"Build path: {BUILD_PATH}")

build_check = out(f"{BUILD_PATH} {DEFAULT_VPROJECT_ARGS}  --buildonly")
if (build_check.__len__() != 0):
    ERRORS += 1
    print(build_check)
    report_exit_status()
    sys.exit(1)

build_check = out(f"{BUILD_PATH} {DEFAULT_VERSEFILE_ARGS}  --buildonly")
if (build_check.__len__() != 0):
    ERRORS += 1
    print(build_check)
    report_exit_status()
    sys.exit(1)

FOO_STR_ARG="--args=\"\\\"foo\\\"\""
Test0_EXPECTED=['42', '(int)', '42.000000', '(float)', '42', '(string)', 'true', '(logic)']
run_batch_test("Test0*", Test0_EXPECTED)
run_target_test("Test0", "")

run_target_test("Test1RInt --args=1", 1, int)
run_target_test("Test1RFloat --args=2.0", 2.0, float)
run_target_test(f"Test1RString {FOO_STR_ARG}", "foo (string)")
run_target_test("Test1RLogic --args=1", "true (logic)")
run_target_test("Test1IVoid --args=1", "")
run_target_test("Test1FVoid --args=1.0", "")
run_target_test(f"Test1SVoid {FOO_STR_ARG}", "")
run_target_test("Test1VVoid", "")

run_target_test("Test2IFInt --args=1,5", 6, int)
run_target_test("Test2ISString --args=33,\"\\\"bar\\\"\"", "33bar (string)")
run_target_test("Test2VSVoid --args=3,\"\\\"zz\\\"\"", "")

run_single_test("--do=Test2IFInt(1,5)", 6, int)
run_single_test("--do=Test2ISString(33,\"\\\"bar\\\"\")", "33bar (string)")
run_single_test("--do=Test2VSVoid(3,\"\\\"zz\\\"\")", "")

run_single_test("--do=Test2IFInt(1,5);Test2IFInt(1,5);Test2IFInt(1,5)", 6, int)

run_target_test("Test3RString --args=1,5.6,\"\\\"bar\\\"\"", '1 bar (string)')
run_target_test("Test3RFloat --args=1.6,\"\\\"bar\\\"\",33", 1.6, float)
run_target_test("Test3RLogic --args=2.5,3,\"\\\"zz\\\"\"", "true (logic)")
run_target_test("Test3RVoid --args=2.3,3.3,\"\\\"zz\\\"\"", "")

run_target_test("TestReturningNegativeOne", -1, int)
run_target_test("TestReturningNegativeTwo", -2, int)
run_target_test("TestReturningMaxInt", 9223372036854775807, int)
run_target_test("TestReturningLargeFloat", 9223372036854775807.0, float)
run_target_test("TestReturnUknownPrint", "Return argument type is not supported yet: test_class")

run_single_test("--do=Main()", 42, int)
run_single_test("--do=Main", 42, int)
run_single_test("", 42, int) # run Main

run_single_test("--do=Main()", 42, int, DEFAULT_VERSEFILE_ARGS)
run_single_test("--do=Main", 42, int, DEFAULT_VERSEFILE_ARGS)
run_single_test("", 42, int, DEFAULT_VERSEFILE_ARGS) # run Main

report_exit_status()
sys.exit(ERRORS)
