/*
 * Scenes with triangle meshes (host code only; copied from the kernel_slicer port and adapted to the original Scene
 * with GeometryList, pointers to lights and a map of light materials):
 *  - LoadObjIntoCornellBox: a Cornell box scene of SmallVCM where the spheres are replaced by an OBJ model;
 *  - LoadHydraScene: a scene in Hydra XML format (LiteScene): meshes, rectangle area lights, sky light, camera.
 * SmallVCM materials have no textures, so textured materials are approximated by the average texture color.
 */
#ifndef __SCENE_LOADERS_H__
#define __SCENE_LOADERS_H__

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "scene.h"
#include "LiteMath.h"
#include "cmesh4.h"
#include "mesh_load_obj.h"
#include "hydraxml.h"

namespace scene_loaders
{

inline Vec3f ToVec3f(const LiteMath::float4 &v) { return Vec3f(v.x, v.y, v.z); }
inline LiteMath::float4 ToFloat4(const Vec3f &v, float w) { return LiteMath::float4(v.x, v.y, v.z, w); }
inline GeometryList &Geometry(Scene &oScene) { return *static_cast<GeometryList*>(oScene.mGeometry); }

// Adds triangles of a mesh transformed with aMatrix; aMatIdOfTri gives SmallVCM material of every triangle
template<typename MatFunc>
inline void AddMesh(Scene &oScene, const cmesh4::SimpleMesh &aMesh, const LiteMath::float4x4 &aMatrix, MatFunc aMatIdOfTri)
{
    GeometryList &list = Geometry(oScene);
    list.mGeometry.reserve(list.mGeometry.size() + aMesh.TrianglesNum());
    for(size_t t = 0; t < aMesh.TrianglesNum(); t++)
    {
        Vec3f p[3];
        for(int j = 0; j < 3; j++)
            p[j] = ToVec3f(aMatrix * aMesh.vPos4f[aMesh.indices[3*t + j]]);
        if(Cross(p[1] - p[0], p[2] - p[0]).LenSqr() == 0.f) // degenerate triangle, no normal
            continue;
        list.mGeometry.push_back(new Triangle(p[0], p[1], p[2], aMatIdOfTri(t)));
    }
}

// Cornell box of SmallVCM (lights and walls of aBoxMask) without spheres, with an OBJ model standing on the floor,
// rotated by aRotationDeg degrees around the vertical axis; aSize is the largest extent of the model (the box is 2.56
// wide); the material is glossy white or, with aGlass, clear glass as the glass ball of SmallVCM
inline bool LoadObjIntoCornellBox(Scene &oScene, const Vec2i &aResolution, uint aBoxMask, const std::string &aObjPath,
                                  float aRotationDeg = 0.f, float aSize = 1.6f, bool aGlass = false)
{
    const uint spheres = Scene::kBothSmallSpheres | Scene::kBothLargeSpheres;
    oScene.LoadCornellBox(aResolution, aBoxMask & ~spheres);

    cmesh4::SimpleMesh mesh = cmesh4::LoadMeshFromObj(aObjPath.c_str());
    if(mesh.TrianglesNum() == 0)
    {
        printf("Can not load OBJ model %s\n", aObjPath.c_str());
        return false;
    }

    // models are Y-up, the box is Z-up and the camera looks along +Y: (x, y, z) -> (x, -z, y)
    LiteMath::float4 bmin(1e30f), bmax(-1e30f);
    for(const auto &v : mesh.vPos4f)
    {
        bmin = LiteMath::min(bmin, v);
        bmax = LiteMath::max(bmax, v);
    }
    const LiteMath::float4 size = bmax - bmin;
    const float scale = aSize / std::max(size.x, std::max(size.y, size.z));
    const float floorZ = -1.28002f;

    LiteMath::float4x4 m;                       // rotation and scale
    m.set_row(0, LiteMath::float4(scale, 0, 0, 0));
    m.set_row(1, LiteMath::float4(0, 0, -scale, 0));
    m.set_row(2, LiteMath::float4(0, scale, 0, 0));
    m.set_row(3, LiteMath::float4(0, 0, 0, 1));
    m = LiteMath::rotate4x4Z(aRotationDeg * LiteMath::DEG_TO_RAD) * m;
    const LiteMath::float4 c = (bmin + bmax) * 0.5f;
    const LiteMath::float4 center = m * LiteMath::float4(c.x, c.y, c.z, 1.f);
    const float bottom = (m * LiteMath::float4(c.x, bmin.y, c.z, 1.f)).z;
    m.set_col(3, LiteMath::float4(-center.x, 0.024f - center.y, floorZ - bottom, 1.f));

    // material of the model: glossy white or glass
    Material mat;
    if(aGlass)
    {
        mat.mMirrorReflectance = Vec3f(1.f);
        mat.mIOR               = 1.6f;
    }
    else
    {
        mat.mDiffuseReflectance = Vec3f(0.5f);
        mat.mPhongReflectance   = Vec3f(0.3f);
        mat.mPhongExponent      = 50.f;
    }
    const int matId = int(oScene.mMaterials.size());
    oScene.mMaterials.push_back(mat);

    AddMesh(oScene, mesh, m, [matId](size_t) { return matId; });

    std::string name = aObjPath.substr(aObjPath.find_last_of("/\\") + 1);
    name = name.substr(0, name.find_last_of('.'));
    oScene.mSceneName    = name + oScene.mSceneName.substr(oScene.mSceneName.find(" + "));
    oScene.mSceneAcronym = name + oScene.mSceneAcronym.substr(oScene.mSceneAcronym.find('_'));
    printf("Model:   %s, %zu triangles\n", aObjPath.c_str(), mesh.TrianglesNum());
    return true;
}

inline Vec3f ReadVec3(const pugi::xml_node &aNode, Vec3f aDefault)
{
    if(!aNode)
        return aDefault;
    std::wstringstream in(aNode.attribute(L"val").as_string());
    Vec3f res = aDefault;
    in >> res.x >> res.y >> res.z;
    return res;
}

// Average color of an RGBA8 texture of Hydra (.image4ub: width, height, pixels), linear
inline Vec3f AverageTextureColor(const std::string &aPath)
{
    std::ifstream fin(aPath, std::ios::binary);
    int wh[2] = {0, 0};
    fin.read((char*)wh, sizeof(wh));
    if(!fin || wh[0] <= 0 || wh[1] <= 0)
        return Vec3f(1.f);
    std::vector<uint32_t> data(size_t(wh[0]) * size_t(wh[1]));
    fin.read((char*)data.data(), data.size() * sizeof(uint32_t));
    double sum[3] = {0, 0, 0};
    for(uint32_t px : data)
        for(int c = 0; c < 3; c++)
            sum[c] += std::pow(double((px >> (8*c)) & 0xFF) / 255.0, 2.2);
    return Vec3f(float(sum[0]/data.size()), float(sum[1]/data.size()), float(sum[2]/data.size()));
}

// Hydra XML scene: meshes, rectangle area lights and sky light, the first camera. Materials are approximated with
// SmallVCM materials (diffuse + Phong, mirror, glass): diffuse, gltf, hydra_material (diffuse color), plastic, rough_conductor
// and dielectric; the Phong exponent of a rough material is 2/alpha^2 - 2
inline bool LoadHydraScene(Scene &oScene, const Vec2i &aResolution, const std::string &aXmlPath)
{
    hydra_xml::HydraScene hscene;
    if(hscene.LoadState(aXmlPath) != 0)
    {
        printf("Can not load Hydra scene %s\n", aXmlPath.c_str());
        return false;
    }
    delete oScene.mGeometry;
    oScene.mGeometry = new GeometryList;
    const std::string dir = aXmlPath.substr(0, aXmlPath.find_last_of("/\\") + 1);

    // textures: average colors
    std::map<int, Vec3f> texColor;
    for(auto node : hscene.TextureNodes())
        texColor[node.attribute(L"id").as_int()] = AverageTextureColor(dir + hydra_xml::ws2s(node.attribute(L"loc").as_string()));
    auto texOf = [&](const pugi::xml_node &aNode) {
        const auto tex = aNode.child(L"texture");
        return tex ? texColor[tex.attribute(L"id").as_int()] : Vec3f(1.f);
    };

    // materials
    std::map<int, int> matIdOfHydra;
    for(auto node : hscene.MaterialNodes())
    {
        const std::wstring type = node.attribute(L"type").as_string();
        Material mat;
        if(type == L"diffuse")
            mat.mDiffuseReflectance = ReadVec3(node.child(L"reflectance"), Vec3f(0.5f)) * texOf(node.child(L"reflectance"));
        else if(type == L"gltf")
        {
            const Vec3f base  = ReadVec3(node.child(L"color"), Vec3f(1.f)) * texOf(node.child(L"color"));
            const float metal = node.child(L"metalness").attribute(L"val").as_float();
            const float gloss = node.child(L"glossiness").attribute(L"val").as_float(0.5f) * texOf(node.child(L"glossiness")).x;
            const float coat  = node.child(L"coat").attribute(L"val").as_float();
            const float spec  = 0.04f + 0.2f * coat;
            mat.mPhongReflectance   = base * metal + Vec3f(spec * (1.f - metal));
            mat.mDiffuseReflectance = base * (1.f - metal) * (1.f - spec);
            mat.mPhongExponent      = 2.f / Sqr(std::max(1.f - gloss, 0.05f));
        }
        else if(type == L"hydra_material")
            mat.mDiffuseReflectance = ReadVec3(node.child(L"diffuse").child(L"color"), Vec3f(0.5f)) *
                                      texOf(node.child(L"diffuse").child(L"color"));
        else if(type == L"plastic") // diffuse base under a dielectric coating
        {
            const float alpha = node.child(L"alpha").attribute(L"val").as_float(0.1f);
            const float spec  = 0.04f;
            mat.mDiffuseReflectance = ReadVec3(node.child(L"reflectance"), Vec3f(0.5f)) * texOf(node.child(L"reflectance")) * (1.f - spec);
            mat.mPhongReflectance   = Vec3f(spec);
            mat.mPhongExponent      = 2.f / Sqr(std::max(alpha, 0.01f)) - 2.f;
        }
        else if(type == L"rough_conductor")
        {
            const float alpha = node.child(L"alpha").attribute(L"val").as_float(0.1f);
            mat.mPhongReflectance = ReadVec3(node.child(L"reflectance"), Vec3f(0.9f)) * texOf(node.child(L"reflectance"));
            mat.mPhongExponent    = 2.f / Sqr(std::max(alpha, 0.01f)) - 2.f;
        }
        else if(type == L"dielectric")
        {
            mat.mMirrorReflectance = Vec3f(1.f);
            mat.mIOR = node.child(L"int_ior").attribute(L"val").as_float(1.5f) / node.child(L"ext_ior").attribute(L"val").as_float(1.f);
        } // emissive materials of light meshes are black: lights are added below
        matIdOfHydra[node.attribute(L"id").as_int()] = int(oScene.mMaterials.size());
        oScene.mMaterials.push_back(mat);
    }

    // meshes and their instances (meshes of lights are skipped: lights are added as triangles below)
    std::vector<cmesh4::SimpleMesh> meshes;
    std::vector<bool>               isLightMesh;
    for(auto node : hscene.GeomNodes())
    {
        meshes.push_back(cmesh4::LoadMeshFromVSGF((dir + hydra_xml::ws2s(node.attribute(L"loc").as_string())).c_str()));
        isLightMesh.push_back(node.attribute(L"light_id") != nullptr);
    }
    std::vector<std::map<int, int>> remaps;
    for(auto list : hscene.RemapLists())
    {
        std::map<int, int> remap;
        for(size_t i = 0; i + 1 < list.size(); i += 2)
            remap[list[i]] = list[i + 1];
        remaps.push_back(remap);
    }
    for(auto inst : hscene.InstancesGeom())
    {
        if(inst.geomId >= meshes.size() || isLightMesh[inst.geomId])
            continue;
        const auto &mesh = meshes[inst.geomId];
        const std::map<int, int> *remap = (inst.rmapId < remaps.size()) ? &remaps[inst.rmapId] : nullptr;
        AddMesh(oScene, mesh, inst.matrix, [&](size_t t) {
            int id = int(mesh.matIndices[t]);
            if(remap && remap->count(id))
                id = remap->at(id);
            return matIdOfHydra.count(id) ? matIdOfHydra[id] : 0;
        });
    }

    // lights: a rectangle in XZ plane of the light emitting along -Y is two triangle area lights
    for(auto light : hscene.InstancesLights())
    {
        const std::wstring type  = light.lightNode.attribute(L"type").as_string();
        const std::wstring shape = light.lightNode.attribute(L"shape").as_string();
        const auto intensity     = light.lightNode.child(L"intensity");
        const Vec3f radiance     = ReadVec3(intensity.child(L"color"), Vec3f(1.f)) *
                                   intensity.child(L"multiplier").attribute(L"val").as_float(1.f);
        if(type == L"area" && shape == L"rect")
        {
            const float a = light.lightNode.child(L"size").attribute(L"half_length").as_float();
            const float b = light.lightNode.child(L"size").attribute(L"half_width").as_float();
            const Vec3f lp[4] = { Vec3f(-a, 0, -b), Vec3f(a, 0, -b), Vec3f(a, 0, b), Vec3f(-a, 0, b) };
            Vec3f p[4];
            for(int i = 0; i < 4; i++)
                p[i] = ToVec3f(light.matrix * ToFloat4(lp[i], 1.f));
            const Vec3f down = ToVec3f(light.matrix * LiteMath::float4(0, -1, 0, 0));
            const int tri[2][3] = { {0, 1, 2}, {2, 3, 0} };
            for(int t = 0; t < 2; t++)
            {
                Vec3f p0 = p[tri[t][0]], p1 = p[tri[t][1]], p2 = p[tri[t][2]];
                if(Dot(Cross(p1 - p0, p2 - p0), down) < 0.f) // emit along -Y of the light
                    std::swap(p1, p2);
                AreaLight *l = new AreaLight(p0, p1, p2);
                l->mIntensity = radiance;
                const int matId = int(oScene.mMaterials.size());
                oScene.mMaterials.push_back(Material());
                oScene.mMaterial2Light[matId] = int(oScene.mLights.size());
                oScene.mLights.push_back(l);
                Geometry(oScene).mGeometry.push_back(new Triangle(p0, p1, p2, matId));
            }
        }
        else if(type == L"sky" && oScene.mBackground == NULL)
        {
            BackgroundLight *l = new BackgroundLight;
            l->mBackgroundColor = radiance;
            l->mScale = 1.f;
            oScene.mBackground = l;
            oScene.mLights.push_back(l);
        }
        else
            printf("Light of type %s (%s) is not supported, skipped\n", hydra_xml::ws2s(type).c_str(), hydra_xml::ws2s(shape).c_str());
    }

    // camera: the field of view of Hydra is vertical, of SmallVCM horizontal; a camera matrix is camera-to-world of
    // Mitsuba (the camera looks along +Z), as in HydraCore3
    for(auto cam : hscene.Cameras())
    {
        Vec3f pos(cam.pos[0], cam.pos[1], cam.pos[2]), forward = Vec3f(cam.lookAt[0], cam.lookAt[1], cam.lookAt[2]) - pos;
        Vec3f up(cam.up[0], cam.up[1], cam.up[2]);
        if(cam.has_matrix)
        {
            pos     = ToVec3f(cam.matrix.get_col(3));
            up      = ToVec3f(cam.matrix.get_col(1));
            forward = ToVec3f(cam.matrix.get_col(2));
        }
        const float aspect = float(aResolution.x) / float(aResolution.y);
        const float fovX   = 2.f * std::atan(std::tan(cam.fov * 0.5f * LiteMath::DEG_TO_RAD) * aspect) / LiteMath::DEG_TO_RAD;
        oScene.mCamera.Setup(pos, forward, up, Vec2f(float(aResolution.x), float(aResolution.y)), fovX);
        break;
    }

    std::string name = aXmlPath.substr(0, aXmlPath.find_last_of("/\\")); // folder of the scene (without /scenelib)
    if(name.size() >= 9 && name.substr(name.size() - 9) == "/scenelib")
        name = name.substr(0, name.size() - 9);
    name = name.substr(name.find_last_of("/\\") + 1);
    oScene.mSceneName    = name;
    oScene.mSceneAcronym = name;
    printf("Hydra scene: %s, %zu triangles, %zu lights\n", aXmlPath.c_str(), Geometry(oScene).mGeometry.size(), oScene.mLights.size());
    return true;
}

// Command line options of scenes with meshes
struct Options
{
    std::string mObjPath;            // OBJ model in the Cornell box instead of spheres
    float       mObjRotation = 0.f;  // rotation of the OBJ model around the vertical axis, degrees
    float       mObjSize     = 1.6f; // largest extent of the OBJ model (the box is 2.56 wide)
    bool        mObjGlass    = false;// glass material of the OBJ model instead of glossy white
    std::string mHydraPath;          // scene in Hydra XML format

    // 0: not an option of this struct; 1: parsed (aIdx is moved to the last argument of the option); -1: error
    int Parse(int argc, const char *argv[], int &aIdx)
    {
        const std::string arg(argv[aIdx]);
        const bool withValue = arg == "--obj" || arg == "--hydra" || arg == "--obj-rot" || arg == "--obj-size";
        if(!withValue && arg != "--obj-glass")
            return 0;
        if(withValue && ++aIdx == argc)
        {
            printf("Missing argument of %s, please see help (-h)\n", arg.c_str());
            return -1;
        }
        if(arg == "--obj")            mObjPath  = argv[aIdx];
        else if(arg == "--hydra")     mHydraPath = argv[aIdx];
        else if(arg == "--obj-glass") mObjGlass = true;
        else if(sscanf(argv[aIdx], "%f", arg == "--obj-rot" ? &mObjRotation : &mObjSize) != 1 || mObjSize <= 0.f)
        {
            printf("Invalid argument of %s, please see help (-h)\n", arg.c_str());
            return -1;
        }
        return 1;
    }

    // loads the scene of the options, or the Cornell box aBoxMask without them
    bool Load(Scene &oScene, const Vec2i &aResolution, uint aBoxMask) const
    {
        if(mHydraPath != "")
            return LoadHydraScene(oScene, aResolution, mHydraPath);
        if(mObjPath != "")
            return LoadObjIntoCornellBox(oScene, aResolution, aBoxMask, mObjPath, mObjRotation, mObjSize, mObjGlass);
        oScene.LoadCornellBox(aResolution, aBoxMask);
        return true;
    }
};

inline void PrintHelp()
{
    printf("    --obj <file.obj>\n");
    printf("        Replaces the spheres of the Cornell box scene (-s) with an OBJ model\n");
    printf("    --obj-rot <degrees>\n");
    printf("        Rotates the OBJ model around the vertical axis (default 0)\n");
    printf("    --obj-size <size>\n");
    printf("        Largest extent of the OBJ model, the box is 2.56 wide (default 1.6)\n");
    printf("    --obj-glass\n");
    printf("        Glass material of the OBJ model (default glossy white)\n");
    printf("    --hydra <scene.xml>\n");
    printf("        Loads a scene in Hydra XML format (meshes, materials, rectangle area lights, sky, camera)\n");
}

} // namespace scene_loaders

#endif // __SCENE_LOADERS_H__
