/*
 * lumenis-diarize: who spoke when in a recording, for the transcripts' Speaker IDs (ROADMAP Phase 14;
 * docs/spec/diarization.md). Our own small program on sherpa-onnx's C API (Apache-2.0), built and packaged by
 * scripts/build-diarization.sh / .ps1 beside the application, as whisper-cli is. The editor runs it as a separate
 * process, so a failure in the engine never takes the editor down.
 *
 *   lumenis-diarize --segmentation <model.onnx> --embedding <model.onnx> [--speakers <n>] [--threshold <t>]
 *                   [--threads <n>] [--min-on <seconds>] [--min-off <seconds>] <recording.wav>
 *   lumenis-diarize --version
 *
 * The recording is a mono 16-bit WAVE file at the models' rate (16 kHz); the editor makes it. --speakers gives the
 * number of speakers when it is known; otherwise speakers are told apart by the distance --threshold (smaller: more
 * speakers). Progress goes to standard error as "progress <done> <total>" lines; the result to standard output as one
 * JSON object:
 *
 *   {"speakers": 2, "segments": [{"start": 0.031, "end": 4.218, "speaker": 0}, ...]}
 *
 * with the segments in order of their start, times in seconds and speakers numbered from 0. Exit status 0 on
 * success, 1 with a line on standard error saying why otherwise, 2 for a wrong command line.
 */
#include <sherpa-onnx/c-api/c-api.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LUMENIS_DIARIZE_VERSION "1"

static void usage(void) {
    fprintf(stderr, "usage: lumenis-diarize --segmentation <model.onnx> --embedding <model.onnx> [--speakers <n>] "
                    "[--threshold <t>] [--threads <n>] [--min-on <s>] [--min-off <s>] <recording.wav>\n");
}

/* sherpa-onnx's progress, passed on for the editor's Background Queue. Returning 0 goes on. */
static int32_t progress(int32_t done, int32_t total, void* arg) {
    (void)arg;
    fprintf(stderr, "progress %d %d\n", (int)done, (int)total);
    fflush(stderr);
    return 0;
}

int main(int argc, char** argv) {
    const char* segmentation = NULL;
    const char* embedding = NULL;
    const char* recording = NULL;
    int speakers = 0;
    double threshold = 0.5;
    int threads = 2;
    double minOn = 0.3;
    double minOff = 0.5;
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "--version") == 0) {
            printf("lumenis-diarize " LUMENIS_DIARIZE_VERSION "\n");
            return 0;
        }
        if (strcmp(a, "--help") == 0) {
            usage();
            return 0;
        }
        if (a[0] == '-' && a[1] == '-') {
            if (!value) {
                usage();
                return 2;
            }
            if (strcmp(a, "--segmentation") == 0) segmentation = value;
            else if (strcmp(a, "--embedding") == 0) embedding = value;
            else if (strcmp(a, "--speakers") == 0) speakers = atoi(value);
            else if (strcmp(a, "--threshold") == 0) threshold = atof(value);
            else if (strcmp(a, "--threads") == 0) threads = atoi(value);
            else if (strcmp(a, "--min-on") == 0) minOn = atof(value);
            else if (strcmp(a, "--min-off") == 0) minOff = atof(value);
            else {
                usage();
                return 2;
            }
            ++i;
        } else {
            recording = a;
        }
    }
    if (!segmentation || !embedding || !recording || speakers < 0 || threads < 1) {
        usage();
        return 2;
    }

    SherpaOnnxOfflineSpeakerDiarizationConfig config;
    memset(&config, 0, sizeof(config));
    config.segmentation.pyannote.model = segmentation;
    config.segmentation.num_threads = threads;
    config.segmentation.provider = "cpu";
    config.embedding.model = embedding;
    config.embedding.num_threads = threads;
    config.embedding.provider = "cpu";
    config.clustering.num_clusters = speakers; /* 0: by the threshold */
    config.clustering.threshold = (float)threshold;
    config.min_duration_on = (float)minOn;
    config.min_duration_off = (float)minOff;

    const SherpaOnnxOfflineSpeakerDiarization* sd = SherpaOnnxCreateOfflineSpeakerDiarization(&config);
    if (!sd) {
        fprintf(stderr, "lumenis-diarize: the models could not be loaded (%s, %s)\n", segmentation, embedding);
        return 1;
    }
    const SherpaOnnxWave* wave = SherpaOnnxReadWave(recording);
    if (!wave) {
        fprintf(stderr, "lumenis-diarize: %s is not a mono 16-bit WAVE file\n", recording);
        SherpaOnnxDestroyOfflineSpeakerDiarization(sd);
        return 1;
    }
    const int32_t rate = SherpaOnnxOfflineSpeakerDiarizationGetSampleRate(sd);
    if (wave->sample_rate != rate) {
        fprintf(stderr, "lumenis-diarize: %s is at %d Hz; the models take %d Hz\n", recording, (int)wave->sample_rate,
                (int)rate);
        SherpaOnnxFreeWave(wave);
        SherpaOnnxDestroyOfflineSpeakerDiarization(sd);
        return 1;
    }

    const SherpaOnnxOfflineSpeakerDiarizationResult* result =
        SherpaOnnxOfflineSpeakerDiarizationProcessWithCallback(sd, wave->samples, wave->num_samples, progress, NULL);
    if (!result) {
        fprintf(stderr, "lumenis-diarize: the recording could not be processed\n");
        SherpaOnnxFreeWave(wave);
        SherpaOnnxDestroyOfflineSpeakerDiarization(sd);
        return 1;
    }
    const int32_t count = SherpaOnnxOfflineSpeakerDiarizationResultGetNumSegments(result);
    const SherpaOnnxOfflineSpeakerDiarizationSegment* segments =
        count > 0 ? SherpaOnnxOfflineSpeakerDiarizationResultSortByStartTime(result) : NULL;
    printf("{\"speakers\": %d, \"segments\": [", (int)SherpaOnnxOfflineSpeakerDiarizationResultGetNumSpeakers(result));
    for (int32_t i = 0; i < count && segments; ++i) {
        printf("%s{\"start\": %.3f, \"end\": %.3f, \"speaker\": %d}", i ? ", " : "", (double)segments[i].start,
               (double)segments[i].end, (int)segments[i].speaker);
    }
    printf("]}\n");
    if (segments) SherpaOnnxOfflineSpeakerDiarizationDestroySegment(segments);
    SherpaOnnxOfflineSpeakerDiarizationDestroyResult(result);
    SherpaOnnxFreeWave(wave);
    SherpaOnnxDestroyOfflineSpeakerDiarization(sd);
    return fflush(stdout) == 0 ? 0 : 1;
}
