// Copyright Epic Games, Inc. All Rights Reserved.

// Benchmark for stb_preprocess.
//
//    pp_bench [-n runs] [-I dir]... [-D name[=value]]... [-k] file...
//
// Preprocesses each 'file' once per run, 'runs' times (default 200) after a few untimed warm-up runs, timing each
// preprocess_file call. Includes are resolved relative to the including file, then the -I directories; anything
// else, such as system headers, is served as an empty file. Every file is loaded into memory during the warm-up,
// so the timed runs don't do any file I/O. Comments are stripped while loading, unless -k is given.
//
// Build it from this directory with, for example:
//
//    clang -O2 -msse4.2 -I../.. pp_bench.c ../../preprocessor.c ../../cond_expr.c ../../stb_ds.c ../../stb_alloc.c -o pp_bench
//    cl /O2 /arch:SSE4.2 /DPREPROCESSOR_USE_SSE4_2=1 /I..\.. pp_bench.c ..\..\preprocessor.c ..\..\cond_expr.c ..\..\stb_ds.c ..\..\stb_alloc.c
//
// and run it on the library's own source:
//
//    pp_bench ../../preprocessor.c ../../cond_expr.c ../../stb_ds.c ../../stb_alloc.c

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "preprocessor.h"
#include "stb_alloc.h"
#include "stb_ds.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

//////////////////////////////////////////////////////////////////////////////
//
//  Timer
//

static double now_seconds(void)
{
#ifdef _WIN32
	static LARGE_INTEGER frequency;
	LARGE_INTEGER counter;
	if (frequency.QuadPart == 0)
		QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&counter);
	return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

//////////////////////////////////////////////////////////////////////////////
//
//  In-memory file cache
//

// unresolved includes are all served this empty file, which can't collide with a real path
#define EMPTY_FILE "<empty>"
#define MAX_INCLUDE_DIRS 16

static const char empty_text[16] = {0};

typedef struct
{
	char* text;	 // padded with zeroes for the preprocessor's SSE reads
	size_t length;
} cached_file;

typedef struct
{
	char* key;	// candidate path
	int value;	// index into bench_context.files, or -1 if there's no such file
} path_entry;

typedef struct
{
	cached_file* files;	 // stb_ds array
	path_entry* paths;	 // stb_ds string hash map; its keys are the file names handed to the preprocessor
	size_t total_length;
	int strip;
	const char* include_dirs[MAX_INCLUDE_DIRS];
	int num_include_dirs;
	int unresolved_includes;  // includes not found anywhere, e.g. <stdio.h>
} bench_context;

// TODO: add a better version of this to the library itself (and handle line continuations)
static size_t strip_comments(char* text, size_t length)
{
	char* end = text + length;
	char* s = text;
	char* d = text;

	while (s < end)
	{
		if (s[0] == '/' && s + 1 < end && s[1] == '/')
		{
			while (s < end && *s != '\n')
				++s;
		}
		else if (s[0] == '/' && s + 1 < end && s[1] == '*')
		{
			s += 2;
			while (s < end && !(s[0] == '*' && s + 1 < end && s[1] == '/'))
			{
				if (*s == '\n')
					*d++ = '\n';
				++s;
			}
			s = s + 2 < end ? s + 2 : end;
			*d++ = ' ';	 // a comment separates tokens
		}
		else if (*s == '"' || *s == '\'')
		{
			// copy string and character literals whole, so comment markers inside them are left alone
			char quote = *s;
			*d++ = *s++;
			while (s < end && *s != quote && *s != '\n')
			{
				if (*s == '\\' && s + 1 < end)
					*d++ = *s++;
				*d++ = *s++;
			}
			if (s < end && *s == quote)
				*d++ = *s++;
		}
		else
		{
			*d++ = *s++;
		}
	}

	// keep the zero padding behind the shortened text
	memset(d, 0, (size_t)(end - d));
	return (size_t)(d - text);
}

// Looks 'path' up in the cache, loading it from disk the first time it is seen. Returns the cached name to hand to
// the preprocessor, or NULL if there is no such file. Failed lookups are cached too, so after the warm-up nothing
// here touches the disk.
static const char* find_file(bench_context* ctx, const char* path)
{
	ptrdiff_t index = shgeti(ctx->paths, path);
	cached_file file;
	FILE* f;
	long size;

	if (index >= 0)
		return ctx->paths[index].value >= 0 ? ctx->paths[index].key : NULL;

	f = fopen(path, "rb");
	if (f == NULL)
	{
		shput(ctx->paths, path, -1);
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	if (size < 0)
	{
		fclose(f);
		shput(ctx->paths, path, -1);
		return NULL;
	}
	fseek(f, 0, SEEK_SET);

	// zero filling the tail provides the NUL terminator and the SSE read padding
	file.text = (char*)calloc((size_t)size + 16, 1);
	if (file.text == NULL || fread(file.text, 1, (size_t)size, f) != (size_t)size)
	{
		fprintf(stderr, "Couldn't read '%s'\n", path);
		free(file.text);
		fclose(f);
		shput(ctx->paths, path, -1);
		return NULL;
	}
	fclose(f);
	file.length = ctx->strip ? strip_comments(file.text, (size_t)size) : (size_t)size;
	ctx->total_length += file.length;

	arrput(ctx->files, file);
	shput(ctx->paths, path, (int)arrlen(ctx->files) - 1);
	return ctx->paths[shgeti(ctx->paths, path)].key;
}

static const char* bench_load(const char* filename, void* custom_context, size_t* out_length)
{
	bench_context* ctx = (bench_context*)custom_context;
	ptrdiff_t index;

	if (strcmp(filename, EMPTY_FILE) == 0)
	{
		*out_length = 0;
		return empty_text;
	}
	index = shgeti(ctx->paths, filename);
	if (index < 0 || ctx->paths[index].value < 0)
		return NULL;
	*out_length = ctx->files[ctx->paths[index].value].length;
	return ctx->files[ctx->paths[index].value].text;
}

static void bench_free(const char* filename, const char* loaded_file, void* custom_context)
{
	// the cache owns everything
	(void)filename;
	(void)loaded_file;
	(void)custom_context;
}

// Tries 'dir' + 'path' as an include candidate
static const char* try_include(bench_context* ctx, const char* dir, size_t dir_len, const char* path, unsigned int path_len)
{
	char candidate[1024];

	if (dir_len + 1 + path_len + 1 > sizeof(candidate))
		return NULL;

	memcpy(candidate, dir, dir_len);
	if (dir_len > 0 && dir[dir_len - 1] != '/' && dir[dir_len - 1] != '\\')
		candidate[dir_len++] = '/';
	memcpy(candidate + dir_len, path, path_len);
	candidate[dir_len + path_len] = 0;

	return find_file(ctx, candidate);
}

// Absolute paths as-is, then relative to the including file, then each -I directory; anything else is served
// as an empty file, so system headers don't make the benchmark depend on the machine
static const char* bench_resolve(const char* path, unsigned int path_len, const char* parent, void* custom_context)
{
	bench_context* ctx = (bench_context*)custom_context;
	const char* parent_end = parent;
	const char* resolved;
	const char* p;
	int i;

	if (path[0] == '/' || path[0] == '\\' || (path_len > 1 && path[1] == ':'))
	{
		resolved = try_include(ctx, "", 0, path, path_len);
	}
	else
	{
		for (p = parent; *p; ++p)
			if (*p == '/' || *p == '\\')
				parent_end = p + 1;

		resolved = try_include(ctx, parent, (size_t)(parent_end - parent), path, path_len);
		for (i = 0; resolved == NULL && i < ctx->num_include_dirs; ++i)
			resolved = try_include(ctx, ctx->include_dirs[i], strlen(ctx->include_dirs[i]), path, path_len);
	}

	if (resolved != NULL)
		return resolved;
	ctx->unresolved_includes += 1;
	return EMPTY_FILE;
}

//////////////////////////////////////////////////////////////////////////////
//
//  main
//

typedef struct
{
	const char* name;  // cached name of the file
	size_t output_size;
	double min_time;
	double total_time;
} input_stats;

static int usage(const char* program)
{
	fprintf(stderr, "usage: %s [-n runs] [-I dir]... [-D name[=value]]... [-k] file...\n", program);
	fprintf(stderr, "  -n runs   number of timed runs, each preprocessing every file once (default 200)\n");
	fprintf(stderr, "  -I dir    directory to search for includes, after the including file's directory\n");
	fprintf(stderr, "  -D def    predefined macro, as NAME or NAME=VALUE\n");
	fprintf(stderr, "  -k        keep comments; by default they are stripped while loading\n");
	return 2;
}

// Returns the value of an option given either as "-Xvalue" or "-X value"
static const char* option_value(int argc, char** argv, int* i)
{
	if (argv[*i][2] != 0)
		return argv[*i] + 2;
	if (*i + 1 < argc)
		return argv[++*i];
	return NULL;
}

int main(int argc, char** argv)
{
	bench_context ctx;
	struct stb_arena macro_arena;
	struct macro_definition** macros = NULL;  // stb_ds array, rebuilt before every preprocess_file call
	const char** defines = NULL;			  // stb_ds array of "NAME VALUE" strings
	input_stats* inputs = NULL;				  // stb_ds array
	int runs = 200;
	int warmup_runs = 5;
	double min_time = 1e30, max_time = 0.0, total_time = 0.0;
	size_t output_size = 0;
	int num_diagnostics = 0;
	int i, j;

	memset(&ctx, 0, sizeof(ctx));
	memset(&macro_arena, 0, sizeof(macro_arena));
	ctx.strip = 1;
	sh_new_strdup(ctx.paths);

	for (i = 1; i < argc; ++i)
	{
		const char* value;
		if (argv[i][0] != '-')
		{
			// loaded once all options are known, since -k affects how
			input_stats input = {0};
			input.name = argv[i];
			input.min_time = 1e30;
			arrput(inputs, input);
		}
		else if (strcmp(argv[i], "-k") == 0)
		{
			ctx.strip = 0;
		}
		else if (argv[i][1] == 'n' && (value = option_value(argc, argv, &i)) != NULL)
		{
			runs = atoi(value);
			if (runs <= 0 || runs >= 1000000000)
			{
				fprintf(stderr, "Invalid number of runs specified (%d)\n", runs);
				return -1;
			}
		}
		else if (argv[i][1] == 'I' && (value = option_value(argc, argv, &i)) != NULL)
		{
			if (ctx.num_include_dirs < MAX_INCLUDE_DIRS)
			{
				ctx.include_dirs[ctx.num_include_dirs++] = value;
			}
			else
			{
				fprintf(stderr, "Too many include directories specified (max is %d)\n", MAX_INCLUDE_DIRS);
				return -1;
			}
		}
		else if (argv[i][1] == 'D' && (value = option_value(argc, argv, &i)) != NULL)
		{
			// pp_define takes the text of a #define line, so "NAME=VALUE" becomes "NAME VALUE"
			char* def = (char*)malloc(strlen(value) + 1);
			char* equals;
			if (def == NULL) return -1; // unlikely
			strcpy(def, value);
			equals = strchr(def, '=');
			if (equals != NULL)
				*equals = ' ';
			arrput(defines, def);
		}
		else
		{
			return usage(argv[0]);
		}
	}

	if (arrlen(inputs) == 0)
		return usage(argv[0]);

	for (i = 0; i < (int)arrlen(inputs); ++i)
	{
		const char* name = find_file(&ctx, inputs[i].name);
		if (name == NULL)
		{
			fprintf(stderr, "Couldn't open '%s'\n", inputs[i].name);
			return 1;
		}
		inputs[i].name = name;
	}

	// no custom macros are registered, so the custom macro callbacks are never called
	init_preprocessor(bench_load, bench_free, bench_resolve, NULL, NULL);

	for (i = -warmup_runs; i < runs; ++i)
	{
		double run_time = 0.0;
		size_t run_output = 0;

		for (j = 0; j < (int)arrlen(inputs); ++j)
		{
			input_stats* input = &inputs[j];
			pp_diagnostic* pd = NULL;
			int num_pd = 0;
			char* output;
			double start, elapsed;
			size_t size;
			int k;

			// pp_define definitions are only valid for a single preprocess_file call, so make fresh ones untimed
			stb_arena_free(&macro_arena);
			arrsetlen(macros, 0);
			for (k = 0; k < (int)arrlen(defines); ++k)
				arrput(macros, pp_define(&macro_arena, defines[k]));

			start = now_seconds();
			output = preprocess_file(input->name, &ctx, macros, (int)arrlen(macros), &pd, &num_pd, NULL, 0);
			elapsed = now_seconds() - start;

			if (output == NULL)
			{
				fprintf(stderr, "Preprocessing '%s' failed:\n", input->name);
				for (k = 0; k < num_pd; ++k)
				{
					if (pd[k].where != NULL)
						fprintf(stderr, "    %s(%d): %s\n", pd[k].where[0].filename, pd[k].where[0].line_number, pd[k].message);
					else
						fprintf(stderr, "    %s\n", pd[k].message);
				}
				preprocessor_file_free(output, pd);
				return 1;
			}

			size = (size_t)preprocessor_file_size(output) - 1;	// without the NUL terminator
			preprocessor_file_free(output, pd);

			// every run must do the same work
			if (i == -warmup_runs)
			{
				input->output_size = size;
				num_diagnostics += num_pd;
			}
			else if (size != input->output_size)
			{
				fprintf(stderr, "Output size of '%s' changed between runs (%zu, then %zu bytes)\n", input->name,
						input->output_size, size);
				return 1;
			}

			if (i >= 0)
			{
				if (elapsed < input->min_time)
					input->min_time = elapsed;
				input->total_time += elapsed;
			}
			run_time += elapsed;
			run_output += size;
		}

		if (i == -warmup_runs)
		{
			output_size = run_output;
			if (num_diagnostics > 0)
				fprintf(stderr, "note: preprocessing produced %d diagnostics\n", num_diagnostics);
		}

		if (i < 0)
			continue;  // warm-up runs aren't measured

		if (run_time < min_time)
			min_time = run_time;
		if (run_time > max_time)
			max_time = run_time;
		total_time += run_time;
	}

	printf("input:    %d files given, %d loaded in total, %zu bytes", (int)arrlen(inputs), (int)arrlen(ctx.files),
		   ctx.total_length);
	printf(" (%d unresolved includes per run served empty)\n", ctx.unresolved_includes / (runs + warmup_runs));
	printf("output:   %zu bytes per run\n", output_size);
	printf("runs:     %d (after %d warm-up runs), each preprocessing every file once\n", runs, warmup_runs);
	printf("time:     min %.3f ms, max %.3f ms, average %.3f ms per run\n", min_time * 1e3, max_time * 1e3,
		   total_time / runs * 1e3);
	printf("speed:    %.1f MB/s of output on average, %.1f MB/s best (1 MB = 10^6 bytes)\n",
		   (double)output_size * runs / total_time / 1e6, (double)output_size / min_time / 1e6);

	if (arrlen(inputs) > 1)
	{
		printf("\n%-70s %12s %12s %12s %12s\n", "file", "output", "min ms", "avg ms", "avg MB/s");
		for (i = 0; i < (int)arrlen(inputs); ++i)
			printf("%-70s %12zu %12.3f %12.3f %12.1f\n", inputs[i].name, inputs[i].output_size, inputs[i].min_time * 1e3,
				   inputs[i].total_time / runs * 1e3, (double)inputs[i].output_size * runs / inputs[i].total_time / 1e6);
	}
	for (i = 0; i < (int)arrlen(ctx.files); ++i)
		free(ctx.files[i].text);
	for (i = 0; i < (int)arrlen(defines); ++i)
		free((void*)defines[i]);
	arrfree(ctx.files);
	shfree(ctx.paths);
	arrfree(defines);
	arrfree(macros);
	arrfree(inputs);
	stb_arena_free(&macro_arena);
	return 0;
}
