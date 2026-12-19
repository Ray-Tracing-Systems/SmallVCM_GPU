/*
 * Copyright (C) 2012, Tomas Davidovic (http://www.davidovic.cz)
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom
 * the Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
 * OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * (The above is MIT License: http://en.wikipedia.org/wiki/MIT_License)
 */

#ifndef __CONFIG_H__
#define __CONFIG_H__

#include <vector>
#include <cmath>
#include <time.h>
#include <cstdlib>
#include "math.h"
#include "ray.h"
#include "geometry.h"
#include "camera.h"
#include "framebuffer.h"
#include "scene.h"
#include "eyelight.h"
#include "pathtracer.h"
#include "bsdf.h"
#include "vertexcm.h"
#include "html_writer.h"
#ifdef SMALLVCM_VK
#include "scene_loaders.h" // scenes with meshes, GPU only
#endif

#ifndef NO_OMP
#include <omp.h>
#endif
#include <string>
#include <set>
#include <sstream>

// Renderer configuration, holds algorithm, scene, and all other settings
struct Config
{
    enum Algorithm
    {
        kEyeLight,
        kPathTracing,
        kLightTracing,
        kProgressivePhotonMapping,
        kBidirectionalPhotonMapping,
        kBidirectionalPathTracing,
        kVertexConnectionMerging,
        kAlgorithmMax
    };

    static const char* GetName(Algorithm aAlgorithm)
    {
        static const char* algorithmNames[7] =
        {
            "eye light",
            "path tracing",
            "light tracing",
            "progressive photon mapping",
            "bidirectional photon mapping",
            "bidirectional path tracing",
            "vertex connection and merging"
        };

        if(aAlgorithm < 0 || aAlgorithm > 7)
            return "unknown algorithm";

        return algorithmNames[aAlgorithm];
    }

    static const char* GetAcronym(Algorithm aAlgorithm)
    {
        static const char* algorithmNames[7] = {
            "el", "pt", "lt", "ppm", "bpm", "bpt", "vcm" };

        if(aAlgorithm < 0 || aAlgorithm > 7)
            return "unknown";
        return algorithmNames[aAlgorithm];
    }

    const Scene *mScene;
    Algorithm   mAlgorithm;
    int         mIterations;
    float       mMaxTime;
    float       mRadiusFactor;
    float       mRadiusAlpha;
    Framebuffer *mFramebuffer;
    Framebuffer *mAovNormal;     // normal at the first hit of camera paths, NULL ~ not needed
    std::string mAovNormalName;
    int         mNumThreads;
    int         mBaseSeed;
    uint        mMaxPathLength;
    uint        mMinPathLength;
    std::string mOutputName;
    Vec2i       mResolution;
    bool        mFullReport; // ignore scene and algorithm and do html report instead
    bool        mGpu;           // render with the Vulkan port (vk/)
    bool        mGpuSoftwareRT; // software ray tracing on GPU (BVH traversal in shaders)
    bool        mGpuWave;       // wavefront variant on GPU (a kernel per step of paths) instead of megakernels
    bool        mGpuPersistent; // PT megakernel with persistent threads: a subgroup computes samples of one pixel
    float       mOrenNayarSigma; // Oren-Nayar roughness of diffuse materials, degrees (0 ~ Lambert)
    float       mSpotAngle;      // point lights become spot lights with this half-angle, degrees (0 ~ point lights)
#ifdef SMALLVCM_VK
    scene_loaders::Options mSceneOptions; // scenes with meshes (OBJ, Hydra XML), see scene_loaders.h
#endif
};

// Utility function, essentially a renderer factory
AbstractRenderer* CreateRenderer(
    const Config& aConfig,
    const int     aSeed)
{
    const Scene& scene = *aConfig.mScene;

    switch(aConfig.mAlgorithm)
    {
    case Config::kEyeLight:
        return new EyeLight(scene, aSeed);
    case Config::kPathTracing:
        return new PathTracer(scene, aSeed);
    case Config::kLightTracing:
        return new VertexCM(scene, VertexCM::kLightTrace,
            aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed);
    case Config::kProgressivePhotonMapping:
        return new VertexCM(scene, VertexCM::kPpm,
            aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed);
    case Config::kBidirectionalPhotonMapping:
        return new VertexCM(scene, VertexCM::kBpm,
            aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed);
    case Config::kBidirectionalPathTracing:
        return new VertexCM(scene, VertexCM::kBpt,
            aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed);
    case Config::kVertexConnectionMerging:
        return new VertexCM(scene, VertexCM::kVcm,
            aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed);
    default:
        printf("Unknown algorithm!!\n");
        exit(2);
    }
}

// Scene configurations
uint g_SceneConfigs[] = {
    Scene::kGlossyFloor | Scene::kBothSmallSpheres  | Scene::kLightSun,
    Scene::kGlossyFloor | Scene::kLargeMirrorSphere | Scene::kLightCeiling,
    Scene::kGlossyFloor | Scene::kBothSmallSpheres  | Scene::kLightPoint,
    Scene::kGlossyFloor | Scene::kBothSmallSpheres  | Scene::kLightBackground
};

std::string DefaultFilename(
    const uint              aSceneConfig,
    const Scene             &aScene,
    const Config::Algorithm aAlgorithm)
{
    std::string filename;
    // if scene has glossy floor, name will be prefixed by g
    if((aSceneConfig & Scene::kGlossyFloor) != 0)
        filename = "g";

    // We use scene acronym
    filename += aScene.mSceneAcronym;

    // We add acronym of the used algorithm
    filename += "_";
    filename += Config::GetAcronym(aAlgorithm);

    // And it will be written as bmp
    filename += ".bmp";

    return filename;
}

// Utility function, gives length of array
template <typename T, size_t N>
inline int SizeOfArray( const T(&)[ N ] )
{
    return int(N);
}

void PrintRngWarning()
{
#if defined(LEGACY_RNG)
    printf("The code was compiled with LEGACY_RNG.\n");
    printf("It will be using Tiny Encryption Algorithm-based"
        "random number generator.\n");
    printf("This is worse than the Mersenne Twister from C++11.\n");
    printf("Undefine LEGACY_RNG to use it.\n\n");
#endif
}

void PrintHelp(const char *argv[])
{
    printf("\n");
    printf("Usage: %s [ -s <scene_id> | -a <algorithm> |\n", argv[0]);
    printf("           -t <time> | -i <iteration> | -o <output_name> | --report ]\n\n");
    printf("    -s  Selects the scene (default 0):\n");

    for(int i = 0; i < SizeOfArray(g_SceneConfigs); i++)
        printf("          %d    %s\n", i, Scene::GetSceneName(g_SceneConfigs[i]).c_str());

    printf("    -a  Selects the rendering algorithm (default vcm):\n");

    for(int i = 0; i < (int)Config::kAlgorithmMax; i++)
        printf("          %-3s  %s\n",
            Config::GetAcronym(Config::Algorithm(i)),
            Config::GetName(Config::Algorithm(i)));

    printf("    -t  Number of seconds to run the algorithm\n");
    printf("    -i  Number of iterations to run the algorithm (default 1)\n");
    printf("    -r  Resolution WxH (default 512x512)\n");
    printf("    --gpu, --gpu-sw  Render on GPU with hardware / software ray tracing\n");
    printf("    --wave  Wavefront variant on GPU (a kernel per step of paths) instead of megakernels\n");
    printf("    --persistent  PT megakernel with persistent threads on GPU (iterations: multiple of the subgroup size)\n");
    printf("    --oren-nayar <sigma>  Oren-Nayar diffuse reflectance with roughness sigma (degrees) for all diffuse materials\n");
    printf("    --spot <angle>  Point lights become spot lights pointing down with the half-angle (degrees)\n");
    printf("    --aov-normal <file.hdr>  Also writes the normal at the first hit of camera paths\n");
#ifdef SMALLVCM_VK
    scene_loaders::PrintHelp();
#endif
    printf("    -o  User specified output name, with extension .bmp or .hdr (default .bmp)\n");
    printf("    --report\n");
    printf("        Renders all scenes using all algorithms and generates an index.html file\n");
    printf("        that displays all images. Obeys the -t and -i options, ignores the rest.\n");
    printf("        Recommended usage: --report -i 1   (fastest preview)\n");
    printf("        Recommended usage: --report -t 10  (takes 5.5 mins)\n");
    printf("        Recommended usage: --report -t 60  (takes 30 mins)\n");
    printf("\n    Note: Time (-t) takes precedence over iterations (-i) if both are defined\n");
}

// Parses command line, setting up config
void ParseCommandline(int argc, const char *argv[], Config &oConfig)
{
    // Parameters marked with [cmd] can be change from command line
    oConfig.mScene         = NULL;                  // [cmd] When NULL, renderer will not run
    oConfig.mAlgorithm     = Config::kAlgorithmMax; // [cmd]
    oConfig.mIterations    = 1;                     // [cmd]
    oConfig.mMaxTime       = -1.f;                  // [cmd]
    oConfig.mOutputName    = "";                    // [cmd]
    oConfig.mAovNormal     = NULL;
    oConfig.mAovNormalName = "";
    oConfig.mNumThreads    = 0;
    oConfig.mBaseSeed      = 1234;
    oConfig.mMaxPathLength = 10;
    oConfig.mMinPathLength = 0;
    oConfig.mResolution    = Vec2i(512, 512);
    oConfig.mFullReport    = false;
    oConfig.mGpu           = false;
    oConfig.mGpuSoftwareRT = false;
    oConfig.mGpuWave       = false;
    oConfig.mGpuPersistent = false;
    oConfig.mOrenNayarSigma = 0.f;
    oConfig.mSpotAngle      = 0.f;
    oConfig.mRadiusFactor  = 0.003f;
    oConfig.mRadiusAlpha   = 0.75f;
    //oConfig.mFramebuffer   = NULL; // this is never set by any parameter

    int sceneID    = 0; // default 0

    // Load arguments
    for(int i=1; i<argc; i++)
    {
        std::string arg(argv[i]);

        // print help string (at any position)
        if(arg == "-h" || arg == "--help" || arg == "/?")
        {
            PrintHelp(argv);
            return;
        }

        if(arg[0] != '-') // all our commands start with -
        {
            continue;
        }
        else if(arg == "--gpu" || arg == "--gpu-sw")
        {
            oConfig.mGpu           = true;
            oConfig.mGpuSoftwareRT = (arg == "--gpu-sw");
        }
        else if(arg == "--wave")
        {
            oConfig.mGpuWave = true;
        }
        else if(arg == "--persistent")
        {
            oConfig.mGpuPersistent = true;
        }
        else if(arg == "--oren-nayar" && i + 1 < argc)
        {
            oConfig.mOrenNayarSigma = float(atof(argv[++i]));
        }
        else if(arg == "--spot" && i + 1 < argc)
        {
            oConfig.mSpotAngle = float(atof(argv[++i]));
        }
        else if(arg == "--aov-normal" && i + 1 < argc)
        {
            oConfig.mAovNormalName = argv[++i];
        }
#ifdef SMALLVCM_VK
        else if(int r = oConfig.mSceneOptions.Parse(argc, argv, i)) // options of scenes with meshes
        {
            if(r < 0)
                return;
        }
#endif
        else if(arg == "-r" && i + 1 < argc) // resolution WxH
        {
            if(sscanf(argv[++i], "%dx%d", &oConfig.mResolution.x, &oConfig.mResolution.y) != 2)
            {
                printf("Invalid resolution %s, must be WxH\n", argv[i]);
                return;
            }
        }
        else if(arg == "--report")
        {
            oConfig.mFullReport = true;
        }
        else if(arg == "-s") // scene to load
        {
            if(++i == argc)
            {
                printf("Missing <sceneID> argument, please see help (-h)\n");
                return;
            }

            std::istringstream iss(argv[i]);
            iss >> sceneID;

            if(iss.fail() || sceneID < 0 || sceneID >= SizeOfArray(g_SceneConfigs))
            {
                printf("Invalid <sceneID> argument, please see help (-h)\n");
                return;
            }
        }
        else if(arg == "-a") // algorithm to use
        {
            if(++i == argc)
            {
                printf("Missing <algorithm> argument, please see help (-h)\n");
                return;
            }

            std::string alg(argv[i]);
            for(int i=0; i<Config::kAlgorithmMax; i++)
                if(alg == Config::GetAcronym(Config::Algorithm(i)))
                    oConfig.mAlgorithm = Config::Algorithm(i);

            if(oConfig.mAlgorithm == Config::kAlgorithmMax)
            {
                printf("Invalid <algorithm> argument, please see help (-h)\n");
                return;
            }
        }
        else if(arg == "-i") // number of iterations to run
        {
            if(++i == argc)
            {
                printf("Missing <iteration> argument, please see help (-h)\n");
                return;
            }

            std::istringstream iss(argv[i]);
            iss >> oConfig.mIterations;

            if(iss.fail() || oConfig.mIterations < 1)
            {
                printf("Invalid <iteration> argument, please see help (-h)\n");
                return;
            }
        }
        else if(arg == "-t") // number of seconds to run
        {
            if(++i == argc)
            {
                printf("Missing <time> argument, please see help (-h)\n");
                return;
            }

            std::istringstream iss(argv[i]);
            iss >> oConfig.mMaxTime;

            if(iss.fail() || oConfig.mMaxTime < 0)
            {
                printf("Invalid <time> argument, please see help (-h)\n");
                return;
            }

            oConfig.mIterations = -1; // time has precedence
        }
        else if(arg == "-o") // number of seconds to run
        {
            if(++i == argc)
            {
                printf("Missing <output_name> argument, please see help (-h)\n");
                return;
            }

            oConfig.mOutputName = argv[i];

            if(oConfig.mOutputName.length() == 0)
            {
                printf("Invalid <output_name> argument, please see help (-h)\n");
                return;
            }
        }
    }

    // When doing full report, we ignore algorithm and scene settings
    if(oConfig.mFullReport)
        return;

    // Check algorithm was selected
    if(oConfig.mAlgorithm == Config::kAlgorithmMax)
    {
        oConfig.mAlgorithm = Config::kVertexConnectionMerging;
    }

    // Load scene
    Scene *scene = new Scene;
#ifdef SMALLVCM_VK
    if(!oConfig.mSceneOptions.Load(*scene, oConfig.mResolution, g_SceneConfigs[sceneID]))
    {
        delete scene;
        return;
    }
#else
    scene->LoadCornellBox(oConfig.mResolution, g_SceneConfigs[sceneID]);
#endif
    scene->BuildSceneSphere();

    if(oConfig.mOrenNayarSigma > 0.f)
        for(Material& mat : scene->mMaterials)
            if(mat.mDiffuseReflectance.Max() > 0.f)
                mat.mDiffuseRoughness = oConfig.mOrenNayarSigma * PI_F / 180.f;

    if(oConfig.mSpotAngle > 0.f)
        for(AbstractLight*& light : scene->mLights)
            if(const PointLight* point = dynamic_cast<const PointLight*>(light))
            {
                AbstractLight* spot = new SpotLight(point->mPosition, Vec3f(0.f, 0.f, -1.f), point->mIntensity,
                                                    std::cos(oConfig.mSpotAngle * PI_F / 180.f));
                delete light;
                light = spot;
            }

    oConfig.mScene = scene;

    // If no output name is chosen, create a default one
    if(oConfig.mOutputName.length() == 0)
    {
        oConfig.mOutputName = DefaultFilename(g_SceneConfigs[sceneID],
            *oConfig.mScene, oConfig.mAlgorithm);
    }

    // Check if output name has valid extension (.bmp or .hdr) and if not add .bmp
    std::string extension = "";

    if(oConfig.mOutputName.length() > 4) // must be at least 1 character before .bmp
        extension = oConfig.mOutputName.substr(
            oConfig.mOutputName.length() - 4, 4);

    if(extension != ".bmp" && extension != ".hdr")
        oConfig.mOutputName += ".bmp";
}

#endif  //__CONFIG_H__
