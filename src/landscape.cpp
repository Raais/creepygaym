#include "camera_pipeline.h"
#include "landscape.h"
#include "environment_audio.h"
#include "imported_mountain.h"

#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <bit>
#include <cstdint>
#include <cstdlib>
#if defined(CGAME_DEV_UI)
#include <cstdio>
#endif
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace {

// One surface-to-sun vector for sky, terrain, snow, foliage and the shadow bake.
Vector3 SunDirection(const EnvironmentShape& settings) {
    // Preserve the rounded reference vector exactly at its default angles.
    if (settings.sunElevation == 33 && settings.sunAzimuth == 150) return {-0.728f,0.545f,0.420f};
    const float e = settings.sunElevation*DEG2RAD, a = settings.sunAzimuth*DEG2RAD;
    return {std::cos(e)*std::cos(a),std::sin(e),std::cos(e)*std::sin(a)};
}
constexpr Vector2 summit{42.0f, -846.0f};
constexpr Vector3 darkMeadow{0.37f,0.50f,0.18f}, freshMeadow{0.57f,0.70f,0.27f};
constexpr int reflectionWidth = 480;
constexpr int reflectionHeight = 270;
constexpr float lakeZ = -27.0f;

float Sqr(float x) { return x * x; }

float Smooth(float low, float high, float x) {
    const float t = Clamp((x - low) / (high - low), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float BasinRadius(float x, float z, const EnvironmentShape& settings) {
    const float u = x / settings.lakeX;
    const float v = (z - lakeZ) / settings.lakeZ;
    return std::sqrt(Sqr(u) + Sqr(v)) + 0.07f * std::sin(x * 0.15f + z * 0.08f)
           + 0.05f * std::cos(x * 0.08f - z * 0.21f)
           + settings.bankIrregularity*(0.044f*std::sin(x*0.38f-z*0.22f) + 0.029f*std::cos(z*0.43f+x*0.31f));
}

float Region(float x, float z, float cx, float cz, float rx, float rz) {
    return std::exp(-Sqr((x-cx)/rx)-Sqr((z-cz)/rz));
}

float MeadowHeight(float x, float z, const EnvironmentShape& settings) {
    const float width = settings.hillWidth;
    const float hill = 12.5f * settings.hill * Region(x,z,-16,43,55*width,29*width);
    const float shelves = 32*settings.rearShelf*Region(x,z,-69,-111,54*width,37*width)
                        + 28*settings.eastHill*Region(x,z,87,-99,48*width,43*width)
                        + 23*settings.westHill*Region(x,z,-104,-22,38*width,59*width)
                        + 19*settings.eastHill*Region(x,z,104,-37,35*width,56*width)
                        + 24*settings.rearShelf*Region(x,z,66,108,58*width,45*width)
                        + 16*settings.rearShelf*Region(x,z,-94,99,39*width,43*width);
    const float ground = 2.0f + settings.relief*hill + settings.relief*shelves
                         + 1.1f * settings.undulation * std::sin(x * 0.06f) * std::cos(z * 0.07f)
                         + 0.48f * settings.terrainDetail * std::cos(x * 0.17f + z * 0.14f);
    return Lerp(-settings.basinDepth,ground,Smooth(0.67f,1.24f,BasinRadius(x,z,settings)));
}

Vector3 Normal(const auto& height, float x, float z, float d) {
    return Vector3Normalize({height(x-d,z)-height(x+d,z),2*d,height(x,z-d)-height(x,z+d)});
}

Color Lit(Vector3 base, Vector3 normal, Vector3 sun, const EnvironmentShape& settings) {
    const float light = std::max(0.0f,Vector3DotProduct(normal,sun));
    const Vector3 ambient = Vector3Scale(settings.ambient,settings.ambientIntensity);
    const Vector3 color = Vector3Multiply(base,Vector3Add(ambient,Vector3Scale(settings.sunlight,light*settings.sunIntensity)));
    return ColorFromNormalized({Clamp(color.x, 0.0f, 1.0f), Clamp(color.y, 0.0f, 1.0f),
                                Clamp(color.z, 0.0f, 1.0f), 1.0f});
}

struct Geometry {
    std::vector<Vector3> points;
    std::vector<Color> colors;
    std::vector<Vector2> uv;
    std::vector<unsigned short> indices;

    void Add(Vector3 p, Color c) {
        points.push_back(p);
        colors.push_back(c);
    }
    void Card(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Rectangle tile, Color base, Color top) {
        const Vector2 lo{tile.x, tile.y}, hi{tile.x + tile.width, tile.y + tile.height};
        Add(a, base); Add(b, base); Add(c, top);
        Add(c, top); Add(b, base); Add(d, top);
        uv.insert(uv.end(), {{lo.x,hi.y}, {hi.x,hi.y}, lo, lo, {hi.x,hi.y}, {hi.x,lo.y}});
    }
    Mesh Upload() const {
        if (points.empty()) return {};
        static_assert(sizeof(Vector3) == 3 * sizeof(float) && sizeof(Color) == 4);
        Mesh mesh{};
        mesh.vertexCount = static_cast<int>(points.size());
        mesh.triangleCount = static_cast<int>((indices.empty() ? points.size() : indices.size()) / 3);
        mesh.vertices = static_cast<float*>(MemAlloc(points.size() * sizeof(Vector3)));
        mesh.colors = static_cast<unsigned char*>(MemAlloc(colors.size() * sizeof(Color)));
        std::memcpy(mesh.vertices, points.data(), points.size() * sizeof(Vector3));
        std::memcpy(mesh.colors, colors.data(), colors.size() * sizeof(Color));
        if (!uv.empty()) {
            mesh.texcoords = static_cast<float*>(MemAlloc(uv.size() * sizeof(Vector2)));
            std::memcpy(mesh.texcoords, uv.data(), uv.size() * sizeof(Vector2));
        }
        if (!indices.empty()) {
            mesh.indices = static_cast<unsigned short*>(MemAlloc(indices.size() * sizeof(unsigned short)));
            std::memcpy(mesh.indices, indices.data(), indices.size() * sizeof(unsigned short));
        }
        UploadMesh(&mesh, false);
        return mesh;
    }
};

void GridIndices(Geometry& geometry, int nx, int nz) {
    if (nx * nz > 65536) std::abort();
    for (int j = 0; j < nz - 1; ++j) {
        for (int i = 0; i < nx - 1; ++i) {
            const auto a = static_cast<unsigned short>(j * nx + i);
            const auto b = static_cast<unsigned short>(a + 1);
            const auto c = static_cast<unsigned short>(a + nx);
            const auto d = static_cast<unsigned short>(c + 1);
            geometry.indices.insert(geometry.indices.end(), {a, c, b, b, c, d});
        }
    }
}

struct TreeSite {
    Vector3 foot;
    float height;
    float radius;
};

constexpr int maskSize = 512;
constexpr float maskSpacing = 2*Terrain::halfSize/maskSize;

struct StoneSite {
    float x,z,width,depth,height;
};

std::vector<unsigned char> BuildCanopy(const std::vector<TreeSite>& sites) {
    std::vector<unsigned char> canopy(maskSize*maskSize);
    for (const auto& tree : sites) {
        const float radius = std::max(1.1f,tree.radius*1.36f);
        const float x = (tree.foot.x+Terrain::halfSize)/maskSpacing-0.5f;
        const float z = (tree.foot.z+Terrain::halfSize)/maskSpacing-0.5f;
        const float reach = radius/maskSpacing;
        for (int j=std::max(0,int(z-reach));j<=std::min(maskSize-1,int(z+reach));++j) {
            for (int i=std::max(0,int(x-reach));i<=std::min(maskSize-1,int(x+reach));++i) {
                const float weight = 1-Smooth(0.15f,1,(Sqr(i-x)+Sqr(j-z))/Sqr(reach));
                auto& sample = canopy[j*maskSize+i];
                sample = static_cast<unsigned char>(sample+(255-sample)*weight*0.9f);
            }
        }
    }
    return canopy;
}

float CanopyAt(const std::vector<unsigned char>& canopy,float x,float z) {
    const int i = std::clamp(int((x+Terrain::halfSize)/maskSpacing),0,maskSize-1);
    const int j = std::clamp(int((z+Terrain::halfSize)/maskSpacing),0,maskSize-1);
    return canopy[j*maskSize+i]/255.0f;
}

Texture2D BuildLakeHeight(const Terrain& terrain) {
    std::vector<Color> encoded;
    encoded.reserve(terrain.heights.size());
    for (float height : terrain.heights) {
        if (!std::isfinite(height) || height < -256 || height > 256) {
            TraceLog(LOG_WARNING,"LANDSCAPE: terrain exceeds lake height encoding range");
            return {};
        }
        const auto bits = static_cast<unsigned>(std::round((height+256)*(65535.0f/512)));
        encoded.push_back({static_cast<unsigned char>(bits>>8),static_cast<unsigned char>(bits),0,255});
    }
    return LoadTextureFromImage({encoded.data(),Terrain::resolution,Terrain::resolution,1,
                                 PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
}

Texture2D BuildTreeShadows(const Terrain& terrain, const std::vector<TreeSite>& sites,
                           const EnvironmentShape& settings, Vector3 sun,
                           const std::vector<unsigned char>& canopy, const std::vector<StoneSite>& stones) {
    const double start = GetTime();
    constexpr int size = maskSize;
    constexpr float spacing = 2*Terrain::halfSize/size;
    const Vector2 away = Vector2Normalize({-sun.x,-sun.z});
    const Vector2 projection{-sun.x/sun.y,-sun.z/sun.y};
    std::vector<unsigned char> pixels(size*size);
    const auto stamp = [&](Vector2 center, float length, float width, float strength) {
        const float extent = length+width;
        const auto pixel = [](float world) { return (world+Terrain::halfSize)/spacing; };
        const int x0 = std::max(0,static_cast<int>(std::floor(pixel(center.x-extent))));
        const int x1 = std::min(size-1,static_cast<int>(std::ceil(pixel(center.x+extent))));
        const int z0 = std::max(0,static_cast<int>(std::floor(pixel(center.y-extent))));
        const int z1 = std::min(size-1,static_cast<int>(std::ceil(pixel(center.y+extent))));
        for (int j = z0; j <= z1; ++j) {
            for (int i = x0; i <= x1; ++i) {
                const float dx = (i+0.5f)*spacing-Terrain::halfSize-center.x;
                const float dz = (j+0.5f)*spacing-Terrain::halfSize-center.y;
                const float along = (dx*away.x+dz*away.y)/length;
                const float across = (dx*away.y-dz*away.x)/width;
                const float shape = 1.0f-Smooth(0.58f+0.47f*(1-settings.shadowSoftness),1.05f,along*along+across*across);
                pixels[j*size+i] = std::max(pixels[j*size+i],static_cast<unsigned char>(shape*strength));
            }
        }
    };
    for (const auto& tree : sites) {
        const Vector2 foot{tree.foot.x,tree.foot.z};
        const auto project = [&](float fraction) {
            const float rise = tree.height*fraction;
            const auto flat = Vector2Add(foot,Vector2Scale(projection,rise));
            const float slope = terrain.Height(flat.x,flat.y)-tree.foot.y;
            return Vector2Add(foot,Vector2Scale(projection,std::max(0.0f,rise-slope)));
        };
        stamp(project(0.19f),tree.height*0.34f,0.55f,200*settings.contactShadow);
        for (int i = 0; i < 4; ++i) {
            const float fraction = 0.36f + i*0.16f;
            stamp(project(fraction),tree.height*0.27f,(tree.radius*(0.76f-i*0.17f)+0.46f)*settings.shadowWidth,231-i*11.0f);
        }
    }
    for (const auto& stone : stones) {
        if (terrain.Height(stone.x,stone.z) < -stone.height) continue;
        stamp({stone.x,stone.z},stone.width*1.3f+0.15f,stone.depth*1.35f+0.15f,126*settings.contactShadow);
    }
    std::vector<Color> packed(size*size);
    for (int i=0;i<size*size;++i) packed[i] = {pixels[i],canopy[i],0,255};
    auto texture = LoadTextureFromImage({packed.data(),size,size,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    SetTextureWrap(texture,TEXTURE_WRAP_CLAMP);
    SetTextureFilter(texture,TEXTURE_FILTER_BILINEAR);
    TraceLog(LOG_INFO,"LANDSCAPE: %dx%d baked tree shadows in %.2f ms",size,size,(GetTime()-start)*1000);
    return texture;
}

Mesh BuildMeadow(const Terrain& terrain, const EnvironmentShape& settings, Vector3 sun) {
    const auto height = [&](float x, float z) { return MeadowHeight(x,z,settings); };
    const double start = GetTime();
    Geometry geom;
    constexpr int n = Terrain::resolution;
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            const float x = i * Terrain::step - Terrain::halfSize;
            const float z = j * Terrain::step - Terrain::halfSize;
            const float y = terrain.heights[j*n+i];
            const Vector3 normal = Normal(height,x,z,Terrain::step);
            const float patch = 0.5f + 0.28f * std::sin(x * 0.11f + z * 0.08f)
                               + 0.19f * std::cos(z * 0.19f - x * 0.23f);
            Vector3 color = Vector3Lerp(darkMeadow, freshMeadow, patch);
            const float dry = Smooth(0.3f, 0.92f, patch) * Smooth(1, 9, y);
            color = Vector3Lerp(color, {0.60f,0.56f,0.29f}, dry * 0.27f);
            color = Vector3Lerp({0.39f, 0.37f, 0.25f}, color, Smooth(0, 1.5f, y));
            geom.Add({x,y,z}, Lit(color,normal,sun,settings));
        }
    }
    GridIndices(geom, n, n);
    // Extend the finite walking grid into an unwalkable skirt so its edges
    // blend with the foothills instead of ending at an exposed square.
    std::vector<unsigned short> rim;
    for (int i = 0; i < n-1; ++i) rim.push_back(i);
    for (int j = 0; j < n-1; ++j) rim.push_back(j*n + n-1);
    for (int i = n-1; i > 0; --i) rim.push_back((n-1)*n + i);
    for (int j = n-1; j > 0; --j) rim.push_back(j*n);
    for (const float scale : {1.25f, 1.7f, 2.6f, 4.7f, 7.5f}) {
        const auto first = static_cast<unsigned short>(geom.points.size());
        for (const auto index : rim) {
            const auto edge = geom.points[index];
            const float x = edge.x * scale, z = edge.z * scale;
            const float y = -8.0f + (9.0f + 9.0f * std::sin(x * 0.014f + z * 0.010f))
                              * (0.5f + 0.5f * std::cos(z * 0.019f - x * 0.013f));
            const float shade = 0.92f + 0.08f * std::cos(x * 0.027f + z * 0.016f);
            geom.Add({x, Lerp(edge.y,y*settings.skirtHeight,Smooth(1.0f,3.6f,scale)), z}, Lit({0.35f*shade,0.45f*shade,0.26f},{0,1,0},sun,settings));
        }
        for (size_t i = 0; i < rim.size(); ++i) {
            const size_t next = (i + 1) % rim.size();
            const auto a = static_cast<unsigned short>(first + i);
            const auto b = static_cast<unsigned short>(first + next);
            geom.indices.insert(geom.indices.end(), {rim[i], rim[next], a, a, rim[next], b});
        }
        for (size_t i = 0; i < rim.size(); ++i) rim[i] = static_cast<unsigned short>(first + i);
    }
    Mesh mesh = geom.Upload();
    TraceLog(LOG_INFO,"LANDSCAPE: meadow mesh generation and upload %.2f ms",(GetTime()-start)*1000);
    return mesh;
}

constexpr Rectangle fullTile{0,0,1,1};

float UnitRandom(std::mt19937& engine) {
    return static_cast<float>(engine() >> 8) / 16777216.0f;
}

void PlantCard(Geometry& mesh, Vector3 foot, float angle, float width, float height, Rectangle tile,
               Color bottom, Color top) {
    const Vector3 side{std::cos(angle)*width*0.5f,0,std::sin(angle)*width*0.5f};
    const Vector3 a = Vector3Subtract(foot,side), b = Vector3Add(foot,side);
    mesh.Card(a,b,Vector3Add(a,{0,height,0}),Vector3Add(b,{0,height,0}),tile,bottom,top);
}

void AddDetailedTree(Geometry& trunks, Geometry& foliage, const TreeSite& tree, float angle,
                     unsigned int seed, Vector3 sun) {
    std::mt19937 engine(seed);
    const auto random = [&] { return UnitRandom(engine); };
    const float height = tree.height, radius = tree.radius;
    const Vector3 bend{(random()-0.5f)*radius*0.68f,0,(random()-0.5f)*radius*0.68f};
    const auto axis = [&](float t) {
        return Vector3Add(Vector3Add(tree.foot,{0,t*height-0.15f,0}),Vector3Scale(bend,t*t));
    };
    constexpr int sides = 5;
    for (int ring = 0; ring < 3; ++ring) {
        const float t0 = ring/3.0f, t1 = (ring+1)/3.0f;
        for (int k = 0; k < sides; ++k) {
            const float a = angle+2*PI*k/sides, b = angle+2*PI*(k+1)/sides;
            const Vector3 u{std::cos(a),0,std::sin(a)}, v{std::cos(b),0,std::sin(b)};
            const float r0 = radius*Lerp(0.070f,0.003f,t0), r1 = radius*Lerp(0.070f,0.003f,t1);
            const Vector3 p = Vector3Add(axis(t0),Vector3Scale(u,r0));
            const Vector3 q = Vector3Add(axis(t0),Vector3Scale(v,r0));
            const Vector3 r = Vector3Add(axis(t1),Vector3Scale(u,r1));
            const Vector3 s = Vector3Add(axis(t1),Vector3Scale(v,r1));
            const float light = 0.77f + 0.20f * std::max(0.0f,
                Vector3DotProduct(Vector3Normalize(Vector3Add(u,v)),sun));
            const Color tint = ColorFromNormalized({light,light,light*0.99f,1});
            const float tileHeight = height/1.6f;
            const Rectangle tile{(k+1.0f)/sides,-t1*tileHeight,-1.0f/sides,(t1-t0)*tileHeight};
            trunks.Card(q,p,s,r,tile,tint,tint);
        }
    }
    const float crownBase = Lerp(0.17f,0.29f,random());
    constexpr int levels = 11;
    for (int level = 0; level < levels; ++level) {
        const float t = (level + Lerp(0.15f,0.85f,random())) / levels;
        const int branches = t < 0.76f ? 6 : 4;
        const float heading = angle + level * 2.39996f;
        for (int branch = 0; branch < branches; ++branch) {
            const float bearing = heading + 2*PI*branch/branches + (random()-0.5f)*0.5f;
            const float len = radius * std::pow(1-t,0.66f) * Lerp(0.73f,1.50f,random());
            const Vector3 direction{std::cos(bearing),0,std::sin(bearing)};
            const Vector3 side{-direction.z,0,direction.x};
            const Vector3 root = axis(Lerp(crownBase,0.97f,t)+(random()-0.5f)*0.041f);
            const Vector3 tip = Vector3Add(root,{direction.x*len,len*Lerp(-0.23f,0.50f,random()),direction.z*len});
            const float light = std::min(1.0f, 0.78f + 0.24f * random()
                + 0.09f * std::max(0.0f,Vector3DotProduct(direction,sun)));
            const Color tint = ColorFromNormalized({light,light*0.99f,light*0.95f,1});
            for (int plane = 0; plane < 2; ++plane) {
                const float roll = plane ? 1.05f : -0.36f;
                const float halfWidth = len * (plane ? 0.34f : 0.48f);
                const Vector3 span = Vector3Scale(Vector3Add(Vector3Scale(side,std::cos(roll)),
                                                                 {0,std::sin(roll),0}),halfWidth);
                foliage.Card(Vector3Subtract(root,span),Vector3Add(root,span),
                             Vector3Subtract(tip,span),Vector3Add(tip,span),fullTile,tint,tint);
            }
        }
    }
    const Vector3 leader = axis(0.92f);
    PlantCard(foliage,leader,angle,radius*0.62f,height*0.15f,fullTile,WHITE,WHITE);
    PlantCard(foliage,leader,angle+PI/2,radius*0.62f,height*0.15f,fullTile,WHITE,WHITE);
}

float TreeExposure(const TreeSite& target, const std::vector<TreeSite>& sites, Vector3 sun) {
    float weighted = 0;
    constexpr float levels[]{0.40f,0.67f,0.88f};
    constexpr float weights[]{0.20f,0.46f,0.34f};
    const float horizontal = sun.x*sun.x+sun.z*sun.z;
    for (int level=0;level<3;++level) {
        const Vector3 q{target.foot.x+sun.x*target.radius*0.28f,
            target.foot.y+target.height*levels[level],target.foot.z+sun.z*target.radius*0.28f};
        float tau = 0;
        for (const auto& tree : sites) {
            if (&tree == &target || tree.foot.y+tree.height < q.y) continue;
            const float dx = tree.foot.x-q.x, dz = tree.foot.z-q.z;
            const float r = std::max(0.2f,tree.radius*0.84f);
            const float along = dx*sun.x+dz*sun.z;
            if (along < -r || along > 68*horizontal+r ||
                Sqr(dx*sun.z-dz*sun.x) > Sqr(r)*horizontal) continue;
            const float ry = tree.height*0.40f;
            const Vector3 o{-dx/r,(q.y-tree.foot.y-tree.height*0.57f)/ry,-dz/r};
            const Vector3 d{sun.x/r,sun.y/ry,sun.z/r};
            const float a=Vector3DotProduct(d,d), b=Vector3DotProduct(o,d);
            const float discriminant=b*b-a*(Vector3DotProduct(o,o)-1);
            if (discriminant <= 0) continue;
            const float root=std::sqrt(discriminant);
            const float chord=std::min(68.0f,(-b+root)/a)-std::max(0.05f,(-b-root)/a);
            tau += std::max(0.0f,chord)*0.22f;
            if (tau > 4) break;
        }
        weighted += weights[level]*std::exp(-tau);
    }
    return weighted;
}

float CrownCluster(Vector3 foot) {
    const float x=foot.x, z=foot.z;
    return Clamp(0.5f + 0.24f*std::sin(x*0.092f+0.9f*std::cos(z*0.077f))
                + 0.19f*std::cos(z*0.105f-x*0.028f)
                + 0.07f*std::sin(x*0.31f+z*0.29f),0.0f,1.0f);
}

void BuildForest(const Terrain& terrain, std::vector<TreeSite>& sites, Mesh& trunksMesh,
                 Mesh& treeMesh, Mesh& foliageMesh, const EnvironmentShape& settings, Vector3 sun) {
    if (settings.trees == 0) return;
    const auto ground = [&](float x,float z) { return MeadowHeight(x,z,settings); };
    Geometry trunks, trees, foliage;
    struct CrownRange { size_t begin,end; bool detailed; };
    std::vector<CrownRange> crowns;
    std::mt19937 engine(settings.forestSeed);
    const auto random = [&] { return UnitRandom(engine); };
    int detailed = 0, impostors = 0;
    const auto tree = [&](float x, float z, float height, bool near) {
        height *= settings.treeHeight;
        const Vector3 foot{x,terrain.Height(x,z),z};
        if (foot.y < 0.72f || Normal(ground,x,z,2).y < 0.80f) return;
        for (const auto& other : sites) {
            if (Sqr(other.foot.x-x)+Sqr(other.foot.z-z) < (near ? 16.0f : 6.2f)) return;
        }
        sites.push_back({foot,height,height*Lerp(0.16f,0.27f,random())*settings.treeWidth});
        const float angle = random()*2*PI;
        if (near) {
            const auto start = foliage.points.size();
            AddDetailedTree(trunks,foliage,sites.back(),angle,engine(),sun);
            crowns.push_back({start,foliage.points.size(),true});
            ++detailed;
            return;
        }
        ++impostors;
        const int variant = static_cast<int>(engine() % 4);
        Rectangle tile{variant*0.25f+0.004f,0,0.242f,1};
        if (random() < 0.5f) { tile.x += tile.width; tile.width = -tile.width; }
        const float tone = Lerp(0.59f,0.79f,random())*(z < -92 ? 0.84f : 1.0f);
        const Color bottom = ColorFromNormalized({tone*0.82f,tone*0.88f,tone*0.90f,1});
        const Color top = ColorFromNormalized({tone,tone,tone*0.97f,1});
        const float width = height * Lerp(0.44f,0.57f,random())*settings.treeWidth;
        const Vector3 base = Vector3Subtract(foot,{0,0.25f,0});
        const auto start = trees.points.size();
        PlantCard(trees,base,angle,width,height,tile,bottom,top);
        PlantCard(trees,base,angle+PI/2,width,height,tile,bottom,top);
        crowns.push_back({start,trees.points.size(),false});
    };

    // Reserve specimen trees and the forest edge before packing the background belt.
    if (settings.detailedTrees > 0) {
        tree(-40,12,17,true);
        tree(-30,0,12,true);
        tree(29,8,16,true);
        tree(39,3,12,true);
        for (int i = 0; i < static_cast<int>(28*settings.detailedTrees); ++i) {
            const float x = (i%2 ? -1 : 1)*Lerp(34,104,random());
            tree(x,Lerp(-67,19,random()),Lerp(9,18,random()),true);
        }
    }
    const int cardLimit = static_cast<int>(575*settings.trees);
    for (int i = 0; i < 9800 && impostors < cardLimit; ++i) {
        const float x = Lerp(-124,124,random()), z = Lerp(-126,123,random());
        const float belt = Region(x,z,1,-69,101,22);
        const float west = Region(x,z,-91,-32,35,45);
        const float east = Region(x,z,81,-65,33,58);
        const float rear = Region(x,z,68,85,43,27)+0.62f*Region(x,z,-83,93,27,29);
        const float glade = 1.0f-std::min(0.999f,0.98f*settings.clearing)*std::max(Region(x,z,-60,-105,37,25),Region(x,z,102,-73,22,29));
        const float clusters = 0.66f+0.23f*std::sin(x*0.15f+z*0.11f)+0.10f*std::cos(z*0.27f-x*0.13f);
        const float density = std::max({belt*settings.rearTrees,west*settings.sideTrees,east*settings.sideTrees,rear*settings.rearTrees})
                            *glade*(settings.clusters == 1 ? clusters : Lerp(0.66f,clusters,settings.clusters))*settings.trees;
        if (density < 0.16f || random() > density*density) continue;
        const float height = Lerp(7.5f,18.5f,std::sqrt(random()));
        tree(x,z,settings.treeVariation == 1 ? height : Lerp(13.0f,height,settings.treeVariation),false);
    }
#if defined(CGAME_DEV_UI)
    const char* exportPath = std::getenv("CGAME_CROWN_CSV");
    std::FILE* csv = exportPath ? std::fopen(exportPath,"w") : nullptr;
    if (csv) std::fputs("id,x,y,z,height,exposure,cluster,light\n",csv);
    else if (exportPath) TraceLog(LOG_WARNING,"FOREST: could not open crown CSV");
#endif
    const double lightingStart = GetTime();
    float low=1, high=0, sum=0;
    for (size_t i=0;i<sites.size();++i) {
        const auto& site = sites[i];
        const float exposure = settings.forestSunInfluence > 0 ? TreeExposure(site,sites,sun) : 0.5f;
        low = std::min(low,exposure);
        high = std::max(high,exposure);
        sum += exposure;
        std::uint32_t seed = static_cast<std::uint32_t>(settings.forestSeed) ^
                             (static_cast<std::uint32_t>(i)*0x9e3779b9u);
        seed = (seed ^ (seed >> 16))*0x7feb352du;
        seed = (seed ^ (seed >> 15))*0x846ca68bu;
        const float individual = (seed >> 8)/16777216.0f-0.5f;
        const float cluster = CrownCluster(site.foot)+0.10f*individual;
        const float light = 0.44f+(exposure-0.50f)*settings.forestSunInfluence
                                 +(cluster-0.5f)*settings.forestClusterVariation;
#if defined(CGAME_DEV_UI)
        if (csv) std::fprintf(csv,"%zu,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",i,
                              site.foot.x,site.foot.y,site.foot.z,site.height,exposure,cluster,Clamp(light,0,1));
#endif
        const auto& range = crowns[i];
        auto& mesh = range.detailed ? foliage : trees;
        for (size_t vertex=range.begin;vertex<range.end;++vertex) {
            const float vertical = (mesh.points[vertex].y-site.foot.y)/site.height;
            const float crownLight = Clamp(light+(vertical-0.5f)*0.16f,0.0f,1.0f);
            mesh.colors[vertex].a = static_cast<unsigned char>(std::round(crownLight*255));
        }
    }
#if defined(CGAME_DEV_UI)
    if (csv) std::fclose(csv);
#endif
    const double lightingMs = (GetTime()-lightingStart)*1000;
    std::uint64_t signature = 14695981039346656037ull;
    const auto hash = [&](float value) {
        signature = (signature ^ std::bit_cast<std::uint32_t>(value))*1099511628211ull;
    };
    for (const auto& site : sites) {
        hash(site.foot.x); hash(site.foot.y); hash(site.foot.z); hash(site.height); hash(site.radius);
    }
    for (const auto* mesh : {&trunks,&foliage,&trees}) {
        for (const auto& point : mesh->points) { hash(point.x); hash(point.y); hash(point.z); }
        for (const auto& uv : mesh->uv) { hash(uv.x); hash(uv.y); }
    }
    if (!sites.empty()) TraceLog(LOG_INFO,"FOREST: %zu sites, geometry %llx, exposure %.3f / %.3f / %.3f in %.2f ms",
                               sites.size(),static_cast<unsigned long long>(signature),low,sum/sites.size(),high,lightingMs);
    trunksMesh = trunks.Upload();
    foliageMesh = foliage.Upload();
    treeMesh = trees.Upload();
    TraceLog(LOG_INFO,"LANDSCAPE: %d detailed trees, %d card trees, %d forest triangles",
             detailed,impostors,trunksMesh.triangleCount+foliageMesh.triangleCount+treeMesh.triangleCount);
}

Mesh BuildStones(const Terrain& terrain, const EnvironmentShape& settings,
                const std::vector<unsigned char>& canopy, Vector3 sun, std::vector<StoneSite>& stones) {
    Geometry mesh;
    std::mt19937 engine(705107);
    for (int i=0;i<1100;++i) {
        // Each candidate owns its random stream so density is a nested selection.
        unsigned state = static_cast<unsigned>(engine()) | 1u;
        const auto random = [&] {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            return static_cast<float>(state >> 8)/16777216.0f;
        };
        const float angle = random()*2*PI, spread = random();
        const bool nearBank = i%4 != 0;
        const float dx = std::cos(angle)*settings.lakeX, dz = std::sin(angle)*settings.lakeZ;
        float radius = 1;
        if (nearBank) {
            float wet = 0.60f, dry = 1.48f;
            for (int step=0;step<8;++step) {
                const float middle = (wet+dry)*0.5f;
                if (terrain.Height(dx*middle,lakeZ+dz*middle) < 0) wet = middle;
                else dry = middle;
            }
            radius = (wet+dry)*0.5f+Lerp(-0.058f,0.052f,spread);
        }
        const float x = nearBank ? dx*radius : Lerp(-118,118,random());
        const float z = nearBank ? lakeZ+dz*radius : Lerp(-118,118,random());
        const float y = terrain.Height(x,z);
        const float score = random();
        if (y < -1.25f || (nearBank && y > 1.1f) || score > settings.stoneDensity*0.43f) continue;
        const bool boulder = i%39 == 0 && y > 0.12f;
        const float width = boulder ? Lerp(0.50f,1.4f,random()) : Lerp(0.075f,0.39f,random());
        const float depth = width*Lerp(0.65f,1.25f,random());
        const float height = width*Lerp(0.44f,0.95f,random());
        const float yaw = random()*2*PI;
        const float tone = 1-0.20f*CanopyAt(canopy,x,z);
        std::array<Vector3,13> vertices{};
        for (int k=0;k<6;++k) {
            const float a = yaw+k*PI/3+Lerp(-0.17f,0.17f,random());
            const float rx = std::cos(a)*width*Lerp(0.78f,1.15f,random());
            const float rz = std::sin(a)*depth*Lerp(0.78f,1.15f,random());
            vertices[k] = {x+rx,terrain.Height(x+rx,z+rz)-height*0.37f,z+rz};
            vertices[k+6] = {x+rx*0.74f,y+height*Lerp(0.38f,0.90f,random()),z+rz*0.74f};
        }
        vertices[12] = {x+width*Lerp(-0.26f,0.26f,random()),y+height,z+depth*Lerp(-0.3f,0.3f,random())};
        const auto face = [&](Vector3 a,Vector3 b,Vector3 c) {
            const auto n = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(b,a),Vector3Subtract(c,a)));
            const auto color = Lit({tone*0.53f,tone*0.52f,tone*0.50f},n,sun,settings);
            for (auto point : {a,b,c}) {
                mesh.Add(point,color);
                mesh.uv.push_back({(point.x+point.y*0.54f)*1.15f+score,
                                   (point.z+point.y*0.72f)*1.15f+angle});
            }
        };
        for (int k=0;k<6;++k) {
            const int n=(k+1)%6;
            face(vertices[k],vertices[k+6],vertices[n]);
            face(vertices[n],vertices[k+6],vertices[n+6]);
            face(vertices[k+6],vertices[12],vertices[n+6]);
        }
        stones.push_back({x,z,width,depth,height});
    }
    TraceLog(LOG_INFO,"LANDSCAPE: %d stones, %d triangles",static_cast<int>(stones.size()),static_cast<int>(mesh.points.size()/3));
    return mesh.Upload();
}

Mesh BuildGrass(const Terrain& terrain, const EnvironmentShape& settings,
                const std::vector<unsigned char>& canopy) {
    const auto ground = [&](float x,float z) { return terrain.Height(x,z); };
    Geometry mesh;
    std::mt19937 engine(settings.grassSeed);
    const auto random = [&] { return UnitRandom(engine); };
    int count = 0;
    constexpr int cells = 16;
    constexpr int candidates = 100;
    for (int j=0;j<cells;++j) for(int i=0;i<cells;++i) for(int k=0;k<candidates;++k) {
        const float x = -128+16*(i+random()), z = -128+16*(j+random());
        const float seed = random(), scale = random(), angle = random()*2*PI, tint=random();
        const float y = terrain.Height(x,z);
        if (y < 0.16f || Normal(ground,x,z,1).y < 0.80f) continue;
        const float cover = CanopyAt(canopy,x,z);
        const float patch = std::sin(x*0.21f + std::cos(z*0.13f)) + std::cos(z*0.27f-x*0.17f);
        const float habitat = Clamp(0.42f+patch*0.095f*settings.grassClusters,0.12f,0.77f);
        const float home = Region(x,z,0,32,52,46)*0.26f + 0.17f;
        if (seed > settings.grass*0.58f*(habitat+home)*(1-0.85f*cover)) continue;
        const float height = Lerp(0.10f,Lerp(0.045f,0.17f,scale),settings.grassVariation)*settings.grassHeight;
        const float tone = Lerp(0.74f,1.0f,tint);
        const Color roots = ColorFromNormalized({tone*0.79f,tone*0.93f,tone*0.73f,1});
        const Color tips = ColorFromNormalized({tone*0.94f,tone,tone*0.92f,1});
        const Vector3 foot{x,y-0.024f,z};
        PlantCard(mesh,foot,angle,height*Lerp(0.62f,0.93f,tint)*settings.grassWidth,height,fullTile,roots,tips);
        if (scale>0.24f) PlantCard(mesh,foot,angle+PI/2,height*0.74f*settings.grassWidth,height,fullTile,roots,tips);
        ++count;
    }
    TraceLog(LOG_INFO,"LANDSCAPE: %d grass clumps, %d grass triangles",count,static_cast<int>(mesh.points.size()/3));
    return mesh.Upload();
}

Texture2D LoadCutout(const char* path, int kind) {
    Texture2D texture = LoadTexture(path);
    if (!IsTextureValid(texture)) {
        TraceLog(LOG_WARNING,"LANDSCAPE: could not load %s, generating alpha cutout",path);
        const int width = kind == 0 ? 512 : 128;
        constexpr int height = 128;
        std::vector<Color> texels(width*height);
        for (int j = 0; j < height; ++j) {
            for (int i = 0; i < width; ++i) {
                const float u = ((i%128)+0.5f)/128.0f-0.5f;
                const float v = (j+0.5f)/height;
                const float variation = 0.78f+0.20f*std::sin(v*101+u*19+i/128);
                bool opaque = false;
                if (kind == 0) {
                    opaque = (v > 0.04f && v < 0.91f && std::abs(u) < 0.53f*v*variation)
                             || (v > 0.73f && std::abs(u) < 0.028f);
                } else if (kind == 1) {
                    opaque = v > 0.035f && v < 0.97f &&
                             std::abs(u) < 0.39f*std::sin(v*PI)*variation;
                } else {
                    for (int blade = -4; blade <= 4; ++blade) {
                        if (v > 0.09f*std::abs(blade) &&
                            std::abs(u-blade*0.09f*(1-v)) < 0.012f+0.011f*v) opaque = true;
                    }
                }
                const unsigned char alpha = opaque ? 255 : 0;
                texels[j*width+i] = kind == 2 ? Color{109,115,57,alpha} : Color{62,81,44,alpha};
            }
        }
        texture = LoadTextureFromImage({texels.data(),width,height,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    }
    GenTextureMipmaps(&texture);
    SetTextureWrap(texture,TEXTURE_WRAP_CLAMP);
    SetTextureFilter(texture,TEXTURE_FILTER_TRILINEAR);
    return texture;
}

Texture2D LoadSurface(const char* path, Color base) {
    Texture2D texture = LoadTexture(path);
    if (!IsTextureValid(texture)) {
        TraceLog(LOG_WARNING, "LANDSCAPE: could not load %s, generating fallback surface", path);
        constexpr int size = 128;
        std::vector<Color> pixels(size*size);
        std::mt19937 grain(4417);
        for (int j = 0; j < size; ++j) {
            for (int i = 0; i < size; ++i) {
                const float x = 2*PI*i/size, y = 2*PI*j/size;
                const float value = 6*std::sin(4*x+3*y) + 4*std::cos(9*x-5*y)
                                    + static_cast<float>(grain() % 31) - 15.0f;
                pixels[j*size+i] = {static_cast<unsigned char>(base.r+value),
                                    static_cast<unsigned char>(base.g+value),
                                    static_cast<unsigned char>(base.b+value*0.7f),255};
            }
        }
        texture = LoadTextureFromImage({pixels.data(),size,size,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    }
    GenTextureMipmaps(&texture);
    SetTextureWrap(texture,TEXTURE_WRAP_REPEAT);
    SetTextureFilter(texture,TEXTURE_FILTER_TRILINEAR);
    return texture;
}

Mesh BuildWater(const EnvironmentShape& settings) {
    Geometry geom;
    // The basin is enclosed by dry terrain before these edges.
    const float x = settings.lakeX+18, z = settings.lakeZ+10;
    geom.Add({-x,0,lakeZ-z},WHITE);
    geom.Add({ x,0,lakeZ-z},WHITE);
    geom.Add({-x,0,lakeZ+z},WHITE);
    geom.Add({ x,0,lakeZ+z},WHITE);
    GridIndices(geom, 2, 2);
    return geom.Upload();
}

Texture2D BuildPlume() {
    constexpr int width = 128, height = 24;
    std::array<Color, width * height> pixels{};
    for (int j = 0; j < height; ++j) {
        for (int i = 0; i < width; ++i) {
            const float u = static_cast<float>(i) / (width - 1);
            const float v = static_cast<float>(j) / (height - 1);
            const float center = 0.65f - 0.25f * u + 0.05f * std::sin(u * 15.0f);
            const float core = 1.0f - Smooth(0, 0.13f + 0.11f * u, std::abs(v - center));
            const float wisps = 0.8f + 0.2f * std::cos(31*u + 16*v);
            const float alpha = core * wisps * Smooth(0, 0.12f, u) * (1.0f-Smooth(0.31f,1,u));
            pixels[j*width+i] = {245, 249, 252, static_cast<unsigned char>(179 * alpha)};
        }
    }
    const Image image{pixels.data(), width, height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    const Texture2D texture = LoadTextureFromImage(image);
    SetTextureFilter(texture, TEXTURE_FILTER_BILINEAR);
    return texture;
}

Shader MakeShader(const char* vertex, const char* fragment, const char* name) {
#if defined(__EMSCRIPTEN__)
    const char* header = "#version 300 es\nprecision highp float;\n";
#else
    const char* header = "#version 330\n";
#endif
    const std::string vertexCode = vertex ? std::string(header) + vertex : std::string{};
    const std::string fragmentCode = std::string(header) + fragment;
    const Shader shader = LoadShaderFromMemory(vertex ? vertexCode.c_str() : nullptr, fragmentCode.c_str());
    if (shader.id == rlGetShaderIdDefault()) TraceLog(LOG_ERROR, "LANDSCAPE: %s shader failed", name);
    return shader;
}

constexpr char sceneryVertex[] = R"(
in vec3 vertexPosition;
in vec4 vertexColor;
in vec2 vertexTexCoord;
uniform mat4 mvp;
uniform mat4 matModel;
out vec3 world;
out vec3 surface;
out vec2 mountainUV;
void main() {
    world = (matModel * vec4(vertexPosition, 1.0)).xyz;
    surface = vertexColor.rgb;
    mountainUV = vertexTexCoord;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

constexpr char sceneryFragment[] = R"(
in vec3 world;
in vec3 surface;
in vec2 mountainUV;
uniform sampler2D texture0;
uniform int useMountainBake;
uniform vec4 importedTone;
uniform vec3 importedShade, importedStone, importedHighlight;
uniform sampler2D snowSignals;
uniform vec4 ridgeLook;
uniform vec3 ridgeGreenTint;
uniform float ridgeBias;
uniform vec4 snowControls;
uniform vec3 massifRockTint, snowHighlightTint, snowShadeTint;
uniform vec3 eye;
uniform vec3 hazeColor;
uniform float hazeStrength;
out vec4 pixel;
uniform int preserveHeadroom;
void main() {
    float haze = 1.0 - exp(-length(world - eye) * 0.00058);
    vec2 size = vec2(textureSize(texture0, 0));
    vec3 rgb = useMountainBake != 0 ? texture(texture0,(mountainUV*(size-1.0)+0.5)/size).rgb : surface;
    // Pre-lit preview. Weight palette adjustments by the existing blue snow
    // and dark rock signal; the underlying source lighting stays baked.
    if (useMountainBake == 2) {
        float shade = smoothstep(0.045, 0.25, rgb.b-rgb.r);
        float snow = max(shade, smoothstep(0.25,0.72,max(rgb.r,rgb.b)));
        rgb += shade * importedShade;
        rgb += snow * (1.0-shade) * importedHighlight;
        rgb *= 1.0 + shade*importedTone.x;
        rgb *= 1.0 + snow*(importedTone.y-1.0);
        rgb += (1.0-snow)*importedStone;
        rgb = mix(rgb, rgb+vec3(0.52,0.62,0.74)*(1.0-snow),importedTone.w);
        rgb += (1.0-snow)*massifRockTint;
        if (snowControls.x > -1.0) {
            vec4 signals = texture(snowSignals,mountainUV);
            float threshold = max(0.0,snowControls.x) - snowControls.z;
            float altitude = smoothstep(threshold-snowControls.y,threshold+snowControls.y,signals.b);
            float added = smoothstep(-1.0,0.0,snowControls.x) * altitude * (1.0-signals.r) * (1.0-clamp(snowControls.w*signals.a,0.0,1.0));
            vec3 snowy = mix(snowShadeTint,snowHighlightTint,signals.g);
            float relief = clamp(0.90 + 0.20*dot(rgb,vec3(0.25,0.5,0.25)),0.85,1.12);
            rgb = mix(rgb, snowy*relief,added);
        }
    } else if (useMountainBake == 3) {
        rgb = rgb * importedTone.z + importedStone;
        if (ridgeLook.x > 0.0) {
            vec2 maskSize = vec2(textureSize(snowSignals,0));
            vec3 signals = texture(snowSignals,(mountainUV*(maskSize-1.0)+0.5)/maskSize).rgb;
            float green = clamp(signals.r*ridgeLook.y*ridgeBias,0.0,1.0);
            float dark = clamp(signals.g*ridgeLook.z,0.0,1.0)*(1.0-green);
            float luma = dot(ridgeGreenTint,vec3(0.213,0.715,0.072));
            vec3 vegetation = rgb * (ridgeGreenTint / max(0.35,luma)) * 0.84;
            vec3 scree = rgb * vec3(0.63,0.69,0.76);
            rgb = mix(rgb,(1.0-green-dark)*rgb + green*vegetation + dark*scree,ridgeLook.x);
        }
    }
    pixel = vec4(mix(preserveHeadroom != 0 ? max(rgb,0.0) : clamp(rgb,0.0,1.0), hazeColor, clamp(haze * 0.44*hazeStrength,0.0,1.0)), 1.0);
}
)";

constexpr char cutoutVertex[] = R"(
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
uniform mat4 mvp;
out vec3 world;
out vec2 uv;
out vec3 tint;
out float crownLight;
void main() {
    world = vertexPosition;
    uv = vertexTexCoord;
    tint = vertexColor.rgb;
    crownLight = vertexColor.a;
    gl_Position = mvp * vec4(world,1.0);
}
)";

constexpr char cutoutFragment[] = R"(
in vec3 world;
in vec2 uv;
in vec3 tint;
in float crownLight;
uniform sampler2D texture0;
uniform vec3 eye;
uniform vec3 hazeColor;
uniform float nearHaze;
uniform vec3 materialTint;
uniform sampler2D grassShade;
uniform int drawGrass;
uniform float grassShadowStrength;
uniform vec3 forestLight, forestSunTint, forestShadeTint;
out vec4 pixel;
void main() {
    vec4 sampleColor = texture(texture0,uv);
    if (sampleColor.a < 0.36) discard;
    float haze = 1.0 - exp(-length(world-eye)*0.00072);
    vec3 color = sampleColor.rgb*tint*materialTint;
    if (drawGrass == 1) {
        float shadow = texture(grassShade,(world.xz+128.0)/256.0).r;
        color *= mix(vec3(1.0),vec3(0.50,0.63,0.68),clamp(shadow*grassShadowStrength,0.0,1.0));
    }
    if (drawGrass == 0 && forestLight.x > 0.0) {
        float exposure = smoothstep(0.17,0.82,crownLight);
        vec3 response = mix(forestShadeTint*forestLight.z,forestSunTint*forestLight.y,exposure);
        color *= mix(vec3(1.0),response,forestLight.x);
    }
    pixel = vec4(mix(color,hazeColor,clamp(haze*0.62*nearHaze,0.0,1.0)),1.0);
}
)";

constexpr char barkFragment[] = R"(
in vec3 world;
in vec2 uv;
in vec3 tint;
uniform sampler2D texture0;
uniform vec3 eye;
uniform vec3 hazeColor;
uniform float nearHaze;
uniform vec3 materialTint;
out vec4 pixel;
void main() {
    vec3 color = texture(texture0,uv).rgb*tint*1.19*materialTint;
    float haze = 1.0-exp(-length(world-eye)*0.00072);
    pixel = vec4(mix(color,hazeColor,clamp(haze*0.62*nearHaze,0.0,1.0)),1.0);
}
)";

constexpr char groundFragment[] = R"(
in vec3 world;
in vec3 surface;
uniform sampler2D texture0;
uniform sampler2D dampTexture;
uniform sampler2D shadowTexture;
uniform sampler2D litterTexture, gravelTexture;
uniform float litterStrength;
uniform int reflectedGround;
uniform vec3 eye;
uniform vec3 hazeColor, meadowTint, soilTint;
uniform vec2 basinRadii;
uniform vec4 surfaceLook; // texture scale, strength, brightness, saturation
uniform vec4 groundLook; // shore width, shore dampness, shadow opacity, haze
out vec4 pixel;
void main() {
    if (reflectedGround == 1 && world.y < 0.02) discard;
    vec2 p = world.xz;
    float variation = sin(p.x * 0.67 + p.y * 0.31) * cos(p.y * 0.79 - p.x * 0.24);
    float range = length(world - eye);
    float lakeVicinity = 1.0 - smoothstep(1.15, 1.43, length((p - vec2(0,-27)) / basinRadii));
    float width = 1.10 + 0.72*(0.5+0.5*variation);
    float shore = lakeVicinity * (1.0 - smoothstep(0.04,width*groundLook.x,world.y + variation*0.34));
    float pattern = sin(p.x*0.13 + p.y*0.07 + sin(p.y*0.08)*1.8)
                  + 0.51*cos(p.x*0.18-p.y*0.19);
    float patches = smoothstep(0.2,1.15,pattern);
    float dampness = max(clamp(shore*groundLook.y,0.0,1.0),patches*0.38);
    vec3 grass = mix(texture(texture0,p / (0.31*surfaceLook.x)).rgb,
                     texture(texture0,vec2(p.y-p.x,p.x+p.y)/(0.21*surfaceLook.x)).rgb,0.39);
    vec3 damp = texture(dampTexture,vec2(p.x*0.86+p.y*0.50,p.y*0.86-p.x*0.50)/2.1).rgb;
    float grassValue = dot(grass,vec3(0.213,0.715,0.072)) / 0.41;
    vec3 grassDetail = mix(vec3(grassValue),grass/vec3(0.43,0.42,0.26),0.27);
    grassDetail = clamp(grassDetail,0.48,1.58);
    vec3 soilDetail = clamp(damp / vec3(0.43,0.37,0.25),0.33,1.55);
    vec3 meadowColor = surface * mix(vec3(1.0), grassDetail,surfaceLook.y);
    vec3 bankColor = mix(surface,surface*vec3(0.96,0.78,0.69),0.72) * mix(vec3(1.0),soilDetail,0.71)*soilTint;
    vec3 color = mix(surface, mix(meadowColor,bankColor,dampness), 1.0 - smoothstep(50.0,160.0,range));
    vec2 shadowUv = (p+vec2(128.0))/256.0;
    vec2 ecology = texture(shadowTexture,shadowUv).rg *
        (1.0-smoothstep(124.0,128.0,max(abs(p.x),abs(p.y))));
    float shadow = ecology.r;
    float nearMaterial = 1.0-smoothstep(38.0,120.0,range);
    vec3 litter = texture(litterTexture,p/2.4).rgb;
    vec3 gravel = texture(gravelTexture,p/0.84).rgb;
    float floorWeight = ecology.g * (0.79+0.21*patches) * litterStrength * (1.0-shore);
    color = mix(color, litter * surface * vec3(1.67,1.35,1.24), clamp(floorWeight*nearMaterial,0.0,1.0));
    vec3 shoreStone = gravel * mix(vec3(0.76,0.83,0.84),vec3(0.49,0.65,0.70),clamp(groundLook.y,0.0,1.0));
    color = mix(color,shoreStone,nearMaterial*shore*(0.71+0.23*patches));
    color *= meadowTint*surfaceLook.z;
    if (surfaceLook.w != 1.0) color = mix(vec3(dot(color,vec3(0.213,0.715,0.072))),color,surfaceLook.w);
    color *= mix(vec3(1.0),vec3(0.44,0.56,0.68),clamp(shadow*groundLook.z,0.0,1.0));
    float haze = 1.0 - exp(-range * 0.00082);
    pixel = vec4(mix(color, hazeColor,clamp(haze*0.8*groundLook.w,0.0,1.0)),1.0);
}
)";

constexpr char skyFragment[] = R"(
in vec2 fragTexCoord;
uniform vec3 viewForward;
uniform vec3 viewRight;
uniform vec3 viewUp;
uniform vec3 sunDir;
uniform vec3 horizonColor, skyColor, zenithColor;
uniform sampler2D texture0;
uniform vec4 cloudLook;
uniform vec4 skyLook; // gradient, saturation, disc scale, halo strength
uniform float haloSize;
out vec4 pixel;
void main() {
    vec2 screen = vec2(2.0 * fragTexCoord.x - 1.0, 1.0 - 2.0 * fragTexCoord.y);
    vec3 ray = normalize(viewForward + screen.x * viewRight + screen.y * viewUp);
    float y = max(ray.y, 0.0)*skyLook.x;
    vec3 color = mix(horizonColor,skyColor, smoothstep(0.0, 0.40, y));
    color = mix(color, zenithColor, smoothstep(0.28, 0.90, y));
    if (skyLook.y != 1.0) color = mix(vec3(dot(color,vec3(0.213,0.715,0.072))),color,skyLook.y);
    if (cloudLook.x > 0.0 && ray.y > 0.10) {
        vec2 plane = ray.xz/max(ray.y,0.10);
        float c = cos(cloudLook.w), s = sin(cloudLook.w);
        plane = mat2(c,s,-s,c)*plane*cloudLook.z;
        float mask = texture(texture0,plane/16.0+0.5).r;
        float opacity = smoothstep(cloudLook.y,min(1.0,cloudLook.y+0.50),mask)
                      *smoothstep(0.10,0.21,ray.y)*cloudLook.x;
        color = mix(color,vec3(0.94,0.965,1.0),opacity);
    }
    float sunDistance = length(ray - sunDir);
    color += vec3(0.15, 0.12, 0.08)*skyLook.w*(1.0-smoothstep(0.01,0.09,sunDistance/haloSize));
    color = mix(color, vec3(1.0, 0.99, 0.89), 1.0 - smoothstep(0.008, 0.012, sunDistance/skyLook.z));
    pixel = vec4(color, 1.0);
}
)";

constexpr char stoneFragment[] = R"(
in vec3 world;
in vec3 surface;
in vec2 mountainUV;
uniform sampler2D texture0;
uniform vec3 eye, hazeColor;
uniform int reflectedGround;
out vec4 pixel;
void main() {
    if (reflectedGround == 1 && world.y < 0.02) discard;
    vec3 color = clamp(texture(texture0,mountainUV).rgb*1.90,0.0,1.55)*surface;
    if (world.y < 0.08) color *= vec3(0.82,0.89,0.94);
    float haze = 1.0-exp(-length(world-eye)*0.00068);
    pixel = vec4(mix(color,hazeColor,haze*0.6),1.0);
}
)";

constexpr char lakeFragment[] = R"(
in vec3 world;
uniform sampler2D texture0, terrainHeight;
uniform vec2 shallowLook;
uniform vec2 invFramebufferSize;
uniform vec3 eye;
uniform vec3 waterTint;
uniform vec2 waterLook;
out vec4 pixel;
float readHeight(ivec2 cell) {
    vec2 bytes = floor(texelFetch(terrainHeight,cell,0).rg*255.0+0.5);
    return (bytes.x*256.0+bytes.y)*(512.0/65535.0)-256.0;
}
void main() {
    vec2 grid = clamp((world.xz+128.0)*0.5,0.0,128.0);
    ivec2 cell = min(ivec2(grid),ivec2(127));
    vec2 f = grid-vec2(cell);
    float a = readHeight(cell), b = readHeight(cell+ivec2(1,0));
    float c = readHeight(cell+ivec2(0,1)), d = readHeight(cell+ivec2(1,1));
    float bed = f.x+f.y <= 1.0 ? a+f.x*(b-a)+f.y*(c-a)
                             : d+(1.0-f.x)*(c-d)+(1.0-f.y)*(b-d);
    if (bed >= 0.0) discard;
    vec2 uv = gl_FragCoord.xy * invFramebufferSize;
    // Positive up in the reflected camera preserves X and reverses projection Y.
    uv.y = 1.0 - uv.y;
    float grazing = abs(normalize(eye - world).y);
    vec3 reflected = texture(texture0, uv).rgb;
    float tintWeight = 0.13 + waterLook.y*grazing;
    if (waterLook.x != 1.0) tintWeight = 1.0-(1.0-tintWeight)*waterLook.x;
    float transmitted = shallowLook.x*smoothstep(0.02,0.54,grazing) *
                        exp(bed*shallowLook.y/max(grazing,0.45));
    vec3 mirror = mix(reflected*vec3(0.89,0.98,1.0),waterTint,clamp(tintWeight+transmitted*0.17,0.0,1.0));
    pixel = vec4(mirror,1.0-clamp(transmitted,0.0,0.9));
}
)";

} // namespace

#if defined(CGAME_DEV_UI)
bool CheckCrownExposure() {
    const Vector3 sun = Vector3Normalize({1,0.58f,0});
    std::vector<TreeSite> sites{{{0,0,0},10,2}};
    const float open = TreeExposure(sites.front(),sites,sun);
    sites.push_back({{8,5,0},12,3});
    const float blocked = TreeExposure(sites.front(),sites,sun);
    sites.back().foot.x = -8;
    const float behind = TreeExposure(sites.front(),sites,sun);
    sites.back().foot = {8,5,3*0.84f};
    const float tangent = TreeExposure(sites.front(),sites,sun);
    sites.back().foot = {0,0,0};
    const float inside = TreeExposure(sites.front(),sites,sun);
    return open > 0.999f && blocked >= 0 && blocked < open && behind == open &&
           tangent > 0.999f && inside >= 0 && inside < open;
}
#endif

Terrain::Terrain(const EnvironmentShape& settings) {
    for (int j = 0; j < resolution; ++j) {
        for (int i = 0; i < resolution; ++i) {
            heights[j * resolution + i] = MeadowHeight(i*step-halfSize,j*step-halfSize,settings);
        }
    }
}

float Terrain::Height(float x, float z) const {
    const float gx = Clamp((x + halfSize) / step, 0.0f, resolution - 1.0f);
    const float gz = Clamp((z + halfSize) / step, 0.0f, resolution - 1.0f);
    const int i = std::min(static_cast<int>(gx), resolution-2);
    const int j = std::min(static_cast<int>(gz), resolution-2);
    const float u = gx-i, v = gz-j;
    const float* row = heights.data() + j * resolution + i;
    const float a = row[0], b = row[1], c = row[resolution], d = row[resolution+1];
    // Same diagonal and triangle split as GridIndices.
    if (u + v <= 1.0f) return a + u * (b-a) + v * (c-a);
    return d + (1.0f-u) * (c-d) + (1.0f-v) * (b-d);
}

namespace {
using ImportedHeights = std::vector<unsigned short>;

ImportedHeights LoadImportedHeights(const std::string& path, int n) {
    if (!FileExists(path.c_str())) return {};
    int count = 0;
    unsigned char* data = LoadFileData(path.c_str(),&count);
    ImportedHeights result;
    if (data && count == n*n*2) {
        result.resize(count/2);
        for (size_t i=0;i<result.size();++i) result[i] = data[2*i] | (data[2*i+1]<<8);
        // The offline taper guarantees the lowest sample around the entire apron.
        for (int i=0;i<n;++i) {
            if (result[i] || result[(n-1)*n+i] || result[i*n] || result[i*n+n-1]) {
                result.clear();
                break;
            }
        }
        if (!result.empty() && *std::max_element(result.begin(),result.end()) < 45000) result.clear();
    }
    UnloadFileData(data);
    return result;
}

Mesh BuildImportedMountain(const ImportedHeights& heights, ImportedMountain fit, float rotation, Vector3* summitPoint, int stride = 1, bool* clearOfValley = nullptr) {
    Geometry geom;
    const int n = (fit.grid-1)/stride+1;
    const float sine=std::sin(rotation*DEG2RAD), cosine=std::cos(rotation*DEG2RAD);
    for (int j=0;j<n;++j) for (int i=0;i<n;++i) {
        const float u=i/float(n-1), v=j/float(n-1);
        const float x=(u-0.5f)*fit.width, z=(v-0.5f)*fit.depth;
        const Vector3 point{fit.x+0.5f*fit.width+x*cosine-z*sine,fit.floor+heights[(j*fit.grid+i)*stride]*(fit.rise/65535),
                            fit.z+0.5f*fit.depth+x*sine+z*cosine};
        if (clearOfValley && point.y > 0 &&
            std::abs(point.x) < Terrain::halfSize+16 && std::abs(point.z) < Terrain::halfSize+16)
            *clearOfValley = false;
        geom.Add(point,WHITE);
        geom.uv.push_back({u,v});
        if (summitPoint && point.y > summitPoint->y) *summitPoint = point;
    }
    GridIndices(geom,n,n);
    return geom.Upload();
}
} // namespace

struct Landscape::SceneGeometry {
    Mesh meadow{}, massif{}, trunks{}, treeCards{}, foliage{}, grass{}, water{}, rocks{};
    std::array<Mesh,6> ridges{};
    std::array<bool,6> ridgeEnabled{};
    bool ridgePlacementValid = true;
    Texture2D shadows{}, lakeHeight{};
    Vector3 plumePosition{};
    Vector3 massifCenter{};
    std::vector<unsigned char> canopy;
    EnvironmentShape habitatShape;

    SceneGeometry(const Terrain& terrain,const EnvironmentShape& shape,
                  const ImportedHeights& hero,const ImportedHeights& rock) : habitatShape(shape) {
        const Vector3 sun = SunDirection(shape);
        auto fit = importedMassif;
        const float width = fit.width*shape.mountainWidth/1.65f;
        const float depth = fit.depth*shape.mountainDepth/1.55f;
        fit.x += shape.mountainOffset-150 + (fit.width-width)*0.5f;
        fit.z += (shape.mountainDistance-1.45f)*summit.y + (fit.depth-depth)*0.5f;
        fit.width = width;
        fit.depth = depth;
        fit.rise *= shape.mountainHeight/1.8f;
        fit.floor += shape.massifBase;
        massifCenter = {fit.x+0.5f*fit.width,0,fit.z+0.5f*fit.depth};
        massif = BuildImportedMountain(hero,fit,shape.massifRotation,&plumePosition);
        plumePosition.x += 60;

        struct Ridge {
            float x,z,width,depth,rise,yaw,dx,dz,widthScale,depthScale,riseScale;
        };
        const std::array<Ridge,6> fits{{
            {-225,-425,540,470,175,shape.ridgeRotation,shape.ridgeOffset,shape.westZ,shape.westWidth,shape.ridgeDepth,shape.westRidge/0.830915153f},
            {245,-494,530,450,169,shape.eastYaw,shape.eastX,shape.eastZ,shape.eastWidth,shape.eastDepth,shape.eastRidge/0.752883196f},
            {0,-591,480,350,116,shape.rearYaw,shape.rearX,shape.rearZ,shape.rearWidth,shape.rearDepth,shape.rearRidge/0.584077358f},
            {-490,57,450,510,132,shape.leftYaw,shape.leftX,shape.leftZ,shape.leftWidth,shape.leftDepth,shape.leftRise},
            {490,112,450,510,142,shape.rightYaw,shape.rightX,shape.rightZ,shape.rightWidth,shape.rightDepth,shape.rightRise},
            {14,510,650,420,133,shape.southYaw,shape.southX,shape.southZ,shape.southWidth,shape.southDepth,shape.southRise}
        }};
        for (size_t i=0;i<fits.size();++i) {
            const auto& r = fits[i];
            if (r.riseScale == 0) continue;
            const float w = r.width*r.widthScale*shape.foothillWidth/0.829241097f;
            const float d = r.depth*r.depthScale;
            const float z = r.z+r.dz+(1.17401648f-shape.foothillDistance)*340;
            const float rise = r.rise*r.riseScale*shape.foothillHeight/0.920428753f;
            ImportedMountain patch{r.x+r.dx-w*0.5f,z-d*0.5f,w,d,-24,rise,importedRidge.grid};
            bool clearOfValley = true;
            ridgeEnabled[i] = true;
            ridges[i] = BuildImportedMountain(rock,patch,r.yaw,nullptr,i < 2 ? 1 : 2,&clearOfValley);
            if (!clearOfValley) {
                TraceLog(LOG_WARNING,"LANDSCAPE: ridge %d relief overlaps the walkable valley",static_cast<int>(i+1));
                ridgePlacementValid = false;
            }
        }
        water = BuildWater(shape);
        std::vector<TreeSite> sites;
        BuildForest(terrain,sites,trunks,treeCards,foliage,shape,sun);
        canopy = BuildCanopy(sites);
        std::vector<StoneSite> stones;
        rocks = BuildStones(terrain,shape,canopy,sun,stones);
        grass = BuildGrass(terrain,shape,canopy);
        lakeHeight = BuildLakeHeight(terrain);
        meadow = BuildMeadow(terrain,shape,sun);
        shadows = BuildTreeShadows(terrain,sites,shape,sun,canopy,stones);
    }

    ~SceneGeometry() {
        for (const Mesh& mesh : {meadow,massif,trunks,treeCards,foliage,grass,water,rocks}) {
            if (mesh.vertexCount > 0) UnloadMesh(mesh);
        }
        for (const auto& ridge : ridges) if (ridge.vertexCount) UnloadMesh(ridge);
        UnloadTexture(shadows);
        UnloadTexture(lakeHeight);
    }

    SceneGeometry(const SceneGeometry&) = delete;
    SceneGeometry& operator=(const SceneGeometry&) = delete;

    bool Ready() const {
        if (!ridgePlacementValid) return false;
        for (const Mesh& mesh : {meadow,massif,water,trunks,treeCards,foliage,grass,rocks}) {
            if (mesh.vertexCount > 0 && (!mesh.vboId || mesh.vboId[0] == 0)) return false;
        }
        for (size_t i=0;i<ridges.size();++i) {
            if (ridgeEnabled[i] && (!ridges[i].vboId || !ridges[i].vboId[0])) return false;
        }
        return meadow.vertexCount && massif.vertexCount && water.vertexCount
            && IsTextureValid(shadows) && IsTextureValid(lakeHeight);
    }
};

struct Landscape::FlickerForest {
    Mesh trunks{}, cards{}, foliage{};

    ~FlickerForest() {
        for (const Mesh& mesh : {trunks,cards,foliage})
            if (mesh.vertexCount > 0) UnloadMesh(mesh);
    }
};

void Landscape::SetForestFlicker(const Terrain& terrain, const EnvironmentShape& shape, int seed) {
    auto variant = shape;
    variant.forestSeed = seed;
    // The brief flashes can reuse cluster lighting without the pairwise crown exposure bake.
    variant.forestSunInfluence = 0;
    auto next = std::make_unique<FlickerForest>();
    std::vector<TreeSite> sites;
    BuildForest(terrain,sites,next->trunks,next->cards,next->foliage,variant,sunDirection);
    for (const Mesh& mesh : {next->trunks,next->cards,next->foliage})
        if (mesh.vertexCount > 0 && (!mesh.vboId || !mesh.vboId[0])) return;
    flickerForest = std::move(next);
}

void Landscape::ClearForestFlicker() {
    flickerForest.reset();
}

Landscape::Landscape(const Terrain& terrain, const EnvironmentSettings& settings)
    : scenery(LoadMaterialDefault()), ground(LoadMaterialDefault()), lake(LoadMaterialDefault()),
      bark(LoadMaterialDefault()), stones(LoadMaterialDefault()), sky(MakeShader(nullptr, skyFragment, "sky")),
      plume(BuildPlume()), reflection(LoadRenderTexture(reflectionWidth, reflectionHeight)) {
#if defined(__EMSCRIPTEN__)
    const std::string root = "/assets/runtime/";
#else
    const std::string root = "assets/runtime/";
#endif
    cutout = MakeShader(cutoutVertex,cutoutFragment,"vegetation");
    cutoutEye = GetShaderLocation(cutout,"eye");
    grassDraw = GetShaderLocation(cutout,"drawGrass");
    if (cutout.id != rlGetShaderIdDefault())
        cutout.locs[SHADER_LOC_MAP_SPECULAR] = GetShaderLocation(cutout,"grassShade");
    constexpr std::array names{"trees.png","foliage.png","grass.png"};
    for (size_t i = 0; i < names.size(); ++i) {
        vegetation[i] = LoadMaterialDefault();
        vegetation[i].maps[MATERIAL_MAP_DIFFUSE].texture = LoadCutout((root+names[i]).c_str(),static_cast<int>(i));
    }
    ground.shader = MakeShader(sceneryVertex,groundFragment,"meadow");
    ground.maps[MATERIAL_MAP_DIFFUSE].texture = LoadSurface((root+"meadow.png").c_str(),{129,131,72,255});
    ground.maps[MATERIAL_MAP_SPECULAR].texture = LoadSurface((root+"ground.png").c_str(),{104,89,62,255});
    ground.maps[MATERIAL_MAP_OCCLUSION].texture = LoadSurface((root+"litter.png").c_str(),{104,87,52,255});
    ground.maps[MATERIAL_MAP_EMISSION].texture = LoadSurface((root+"gravel.png").c_str(),{121,110,90,255});
    stones.shader = MakeShader(sceneryVertex,stoneFragment,"stones");
    stones.maps[MATERIAL_MAP_DIFFUSE].texture = LoadSurface((root+"stone.png").c_str(),{112,109,98,255});
    stoneEye = GetShaderLocation(stones.shader,"eye");
    stoneClip = GetShaderLocation(stones.shader,"reflectedGround");
    bark.shader = MakeShader(cutoutVertex,barkFragment,"bark");
    barkEye = GetShaderLocation(bark.shader,"eye");
    bark.maps[MATERIAL_MAP_DIFFUSE].texture = LoadSurface((root+"bark.png").c_str(),{108,91,74,255});
    if (ground.shader.id != rlGetShaderIdDefault()) {
        ground.shader.locs[SHADER_LOC_MAP_NORMAL] = GetShaderLocation(ground.shader,"shadowTexture");
        ground.shader.locs[SHADER_LOC_MAP_SPECULAR] = GetShaderLocation(ground.shader,"dampTexture");
        ground.shader.locs[SHADER_LOC_MAP_OCCLUSION] = GetShaderLocation(ground.shader,"litterTexture");
        ground.shader.locs[SHADER_LOC_MAP_EMISSION] = GetShaderLocation(ground.shader,"gravelTexture");
    }
    groundEye = GetShaderLocation(ground.shader,"eye");
    reflectedGround = GetShaderLocation(ground.shader,"reflectedGround");
    scenery.shader = MakeShader(sceneryVertex, sceneryFragment, "scenery");
    sceneryBake = GetShaderLocation(scenery.shader,"useMountainBake");
    sceneryTone = GetShaderLocation(scenery.shader,"importedTone");
    sceneryShade = GetShaderLocation(scenery.shader,"importedShade");
    sceneryStone = GetShaderLocation(scenery.shader,"importedStone");
    sceneryHighlight = GetShaderLocation(scenery.shader,"importedHighlight");
    const auto loadBake = [&](const char* name, int width, int height) {
        const std::string path = root + name;
        if (!FileExists(path.c_str())) return Texture2D{};
        Texture2D texture = LoadTexture(path.c_str());
        if (texture.width != width || texture.height != height) {
            if (texture.id) UnloadTexture(texture);
            return Texture2D{};
        }
        if (IsTextureValid(texture)) {
            GenTextureMipmaps(&texture);
            SetTextureFilter(texture,TEXTURE_FILTER_TRILINEAR);
            SetTextureWrap(texture,TEXTURE_WRAP_CLAMP);
        }
        return texture;
    };
    terrainHero = LoadImportedHeights(root+"terrain005-height.raw",importedMassif.grid);
    terrainWest = LoadImportedHeights(root+"terrain001-height.raw",importedRidge.grid);
    externalMassif = loadBake("terrain005-bake.png",1024,1024);
    externalWest = loadBake("terrain001-bake.png",512,512);
    snowMask = loadBake("terrain005-snow.png",512,512);
    ridgeMask = loadBake("ridge-material.png",256,256);
    cirrus = loadBake("cirrus-mask.png",512,512);
    if (!IsTextureValid(ridgeMask)) TraceLog(LOG_WARNING,"LANDSCAPE: ridge mask unavailable, using original rock");
    if (!IsTextureValid(cirrus)) TraceLog(LOG_WARNING,"LANDSCAPE: cloud mask unavailable, using clear sky");
    ridgeBiasLoc = GetShaderLocation(scenery.shader,"ridgeBias");
    if (sceneryBake >= 0) scenery.shader.locs[SHADER_LOC_MAP_SPECULAR] = GetShaderLocation(scenery.shader,"snowSignals");
    snowControlsLoc = GetShaderLocation(scenery.shader,"snowControls");
    massifRockLoc = GetShaderLocation(scenery.shader,"massifRockTint");
    snowHighlightLoc = GetShaderLocation(scenery.shader,"snowHighlightTint");
    snowShadeLoc = GetShaderLocation(scenery.shader,"snowShadeTint");
    lake.shader = MakeShader(sceneryVertex, lakeFragment, "lake");
    lake.maps[MATERIAL_MAP_DIFFUSE].texture = reflection.texture;
    if (lake.shader.id != rlGetShaderIdDefault())
        lake.shader.locs[SHADER_LOC_MAP_SPECULAR] = GetShaderLocation(lake.shader,"terrainHeight");
    SetTextureFilter(reflection.texture, TEXTURE_FILTER_BILINEAR);
    skyForward = GetShaderLocation(sky, "viewForward");
    skyRight = GetShaderLocation(sky, "viewRight");
    skyUp = GetShaderLocation(sky, "viewUp");
    skySun = GetShaderLocation(sky, "sunDir");
    sceneryEye = GetShaderLocation(scenery.shader, "eye");
    waterEye = GetShaderLocation(lake.shader, "eye");
    sceneryHaze = GetShaderLocation(scenery.shader,"hazeStrength");
    cutoutTint = GetShaderLocation(cutout,"materialTint");
    basinRadii = GetShaderLocation(ground.shader,"basinRadii");
    sceneryHeadroom = GetShaderLocation(scenery.shader,"preserveHeadroom");
    framebufferSize = GetShaderLocation(lake.shader,"invFramebufferSize");
    uniformsReady = basinRadii >= 0 && framebufferSize >= 0;
    const Vector2 invSize{1.0f/GetRenderWidth(),1.0f/GetRenderHeight()};
    SetShaderValue(lake.shader,framebufferSize,&invSize,SHADER_UNIFORM_VEC2);
    RebuildGeometry(terrain,settings);
}

bool Landscape::RebuildGeometry(const Terrain& terrain,const EnvironmentSettings& settings) {
    if (terrainHero.empty() || terrainWest.empty() || !IsTextureValid(externalMassif) ||
        !IsTextureValid(externalWest) || !IsTextureValid(snowMask) ||
        snowMask.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 || sceneryBake < 0 ||
        sceneryTone < 0 || sceneryShade < 0 || sceneryStone < 0 || sceneryHighlight < 0 ||
        snowControlsLoc < 0 || massifRockLoc < 0 || snowHighlightLoc < 0 || snowShadeLoc < 0) {
        TraceLog(LOG_ERROR,"LANDSCAPE: required Terrain005/Terrain001 height, RGB or snow data missing or invalid; rebuild assets/runtime");
        return false;
    }
    const auto& shape = settings.shape;
    auto replacement = std::make_unique<SceneGeometry>(terrain,shape,terrainHero,terrainWest);
    if (!replacement->Ready()) return false;
    ground.maps[MATERIAL_MAP_NORMAL].texture = replacement->shadows;
    lake.maps[MATERIAL_MAP_SPECULAR].texture = replacement->lakeHeight;
    geometry.swap(replacement);
    importedTone.x = (2.0f-shape.mountainShadow)*0.25f;
    importedTone.w = Clamp((shape.snowCoverage-1.28031993f)*0.6f
                         -(shape.rockExposure-0.756398797f)*0.35f,-0.35f,0.45f);
    importedShade = Vector3Subtract(shape.snowShade,{0.31f,0.50f,0.82f});
    importedStone = Vector3Subtract(shape.rock,{0.392156869f,0.384313732f,0.360784322f});
    importedHighlight = Vector3Subtract(shape.snowLight,{0.976f,0.980f,0.959f});
    newSnowShade = Vector3Add({0.42f,0.62f,0.88f},importedShade);
    newSnowHighlight = Vector3Add({0.98f,0.98f,0.96f},importedHighlight);
    snowBias = (shape.snowCoverage-1.28031993f)*0.18f;
    snowRetention = shape.rockExposure;
    sunDirection = SunDirection(shape);
    const Vector2 radii{shape.lakeX,shape.lakeZ};
    SetShaderValue(sky,skySun,&sunDirection,SHADER_UNIFORM_VEC3);
    SetShaderValue(ground.shader,basinRadii,&radii,SHADER_UNIFORM_VEC2);
    SetLook(settings.look);
    return true;
}

AudioHabitat Landscape::SoundHabitat(const Terrain& terrain,float x,float z) const {
    if (!geometry) return {};
    const auto& canopy = geometry->canopy;
    const float local = CanopyAt(canopy,x,z);
    constexpr Vector2 directions[]{{1,0},{-1,0},{0,1},{0,-1},{0.707f,0.707f},
                                   {-0.707f,0.707f},{0.707f,-0.707f},{-0.707f,-0.707f}};
    float cover = 0;
    for (float radius : {4.0f,8.0f,12.0f})
        for (Vector2 d : directions)
            cover += CanopyAt(canopy,x+d.x*radius,z+d.y*radius);
    const auto& shape = geometry->habitatShape;
    bool shore = false;
    if (BasinRadius(x,z,shape)<1.26f && terrain.Height(x,z)<1.6f)
        for (Vector2 d : directions)
            if (terrain.Height(x+d.x*2.7f,z+d.y*2.7f)<0) shore = true;
    return {Smooth(0.018f,0.31f,cover/24+0.13f*local),local>0.17f || cover/24>0.21f,shore};
}

void Landscape::SetLook(const EnvironmentLook& settings) {
    look = settings;
    const auto bind = [&](Shader shader, const char* name, const void* value, int type) {
        const int location = GetShaderLocation(shader,name);
        if (location < 0) {
            uniformsReady = false;
            TraceLog(LOG_ERROR,"LANDSCAPE: missing tuning uniform %s",name);
        } else {
            SetShaderValue(shader,location,value,type);
        }
    };
    for (Shader shader : {scenery.shader,ground.shader,bark.shader,cutout,stones.shader}) {
        bind(shader,"hazeColor",&look.haze,SHADER_UNIFORM_VEC3);
    }
    for (Shader shader : {bark.shader,cutout}) {
        bind(shader,"nearHaze",&look.nearHaze,SHADER_UNIFORM_FLOAT);
    }
    const Vector3 barkTint = Vector3Scale(look.bark,look.barkBrightness);
    bind(bark.shader,"materialTint",&barkTint,SHADER_UNIFORM_VEC3);
    bind(ground.shader,"meadowTint",&look.meadow,SHADER_UNIFORM_VEC3);
    bind(ground.shader,"soilTint",&look.soil,SHADER_UNIFORM_VEC3);
    const Vector4 surface{look.textureTile,look.textureStrength,look.meadowBrightness,look.meadowSaturation};
    const Vector4 groundValues{look.shoreWidth,look.shoreDampness,look.shadowStrength,look.nearHaze};
    bind(ground.shader,"surfaceLook",&surface,SHADER_UNIFORM_VEC4);
    bind(ground.shader,"groundLook",&groundValues,SHADER_UNIFORM_VEC4);
    bind(sky,"horizonColor",&look.horizon,SHADER_UNIFORM_VEC3);
    bind(sky,"skyColor",&look.sky,SHADER_UNIFORM_VEC3);
    bind(sky,"zenithColor",&look.zenith,SHADER_UNIFORM_VEC3);
    const Vector4 skyValues{look.gradient,look.skySaturation,look.sunDisc,look.sunHalo};
    bind(sky,"skyLook",&skyValues,SHADER_UNIFORM_VEC4);
    const Vector4 cloudLook{IsTextureValid(cirrus) ? look.cloudOpacity : 0.0f,
                            look.cloudThreshold,look.cloudScale,look.cloudHeading*DEG2RAD};
    const Vector4 ridgeLook{IsTextureValid(ridgeMask) ? look.ridgeMaterial : 0.0f,look.ridgeGreen,look.ridgeScree,0};
    bind(sky,"cloudLook",&cloudLook,SHADER_UNIFORM_VEC4);
    bind(scenery.shader,"ridgeLook",&ridgeLook,SHADER_UNIFORM_VEC4);
    bind(scenery.shader,"ridgeGreenTint",&look.ridgeGreenTint,SHADER_UNIFORM_VEC3);
    bind(sky,"haloSize",&look.sunHaloSize,SHADER_UNIFORM_FLOAT);
    bind(lake.shader,"waterTint",&look.water,SHADER_UNIFORM_VEC3);
    const Vector2 waterValues{look.reflection,look.grazingTint};
    bind(lake.shader,"waterLook",&waterValues,SHADER_UNIFORM_VEC2);
    const Vector2 shallow{look.waterClarity,look.waterAbsorption};
    bind(lake.shader,"shallowLook",&shallow,SHADER_UNIFORM_VEC2);
    const Vector3 forestLight{look.forestLighting,look.forestSunGain,look.forestShadeGain};
    bind(cutout,"forestLight",&forestLight,SHADER_UNIFORM_VEC3);
    bind(cutout,"forestSunTint",&look.forestSunTint,SHADER_UNIFORM_VEC3);
    bind(cutout,"forestShadeTint",&look.forestShadeTint,SHADER_UNIFORM_VEC3);
    bind(cutout,"grassShadowStrength",&look.shadowStrength,SHADER_UNIFORM_FLOAT);
    bind(ground.shader,"litterStrength",&look.litterStrength,SHADER_UNIFORM_FLOAT);
}

Landscape::~Landscape() {
    // The render target and scene geometry own the two borrowed texture maps.
    lake.maps[MATERIAL_MAP_DIFFUSE].texture = {};
    lake.maps[MATERIAL_MAP_SPECULAR].texture = {};
    ground.maps[MATERIAL_MAP_NORMAL].texture = {};
    UnloadMaterial(lake);
    UnloadTexture(externalMassif);
    UnloadTexture(externalWest);
    UnloadTexture(snowMask);
    UnloadTexture(ridgeMask);
    UnloadTexture(cirrus);
    UnloadMaterial(scenery);
    UnloadMaterial(ground);
    UnloadMaterial(bark);
    UnloadMaterial(stones);
    UnloadShader(sky);
    UnloadTexture(plume);
    if (extendedReflection.id) UnloadRenderTexture(extendedReflection);
    UnloadRenderTexture(reflection);
    for (const auto& material : vegetation) UnloadMaterial(material);
    if (cutout.id != rlGetShaderIdDefault()) UnloadShader(cutout);
}

bool Landscape::Ready() const {
    if (!geometry || !geometry->Ready()) return false;
    for (const auto& material : vegetation) {
        if (!IsTextureValid(material.maps[MATERIAL_MAP_DIFFUSE].texture)) return false;
    }
    return uniformsReady && ridgeBiasLoc >= 0 && stoneEye >= 0 && stoneClip >= 0 && grassDraw >= 0 && cutoutTint >= 0 && sceneryHaze >= 0 && barkEye >= 0 && reflectedGround >= 0
           && IsTextureValid(bark.maps[MATERIAL_MAP_DIFFUSE].texture)
           && IsTextureValid(ground.maps[MATERIAL_MAP_NORMAL].texture)
           && ground.shader.locs[SHADER_LOC_MAP_NORMAL] >= 0
           && cutoutEye >= 0 && IsTextureValid(plume) && IsRenderTextureValid(reflection) && skyForward >= 0 && skyRight >= 0 && skyUp >= 0
           && skySun >= 0 && sceneryEye >= 0 && waterEye >= 0 && groundEye >= 0
           && ground.shader.locs[SHADER_LOC_MAP_SPECULAR] >= 0
           && IsTextureValid(ground.maps[MATERIAL_MAP_DIFFUSE].texture)
           && IsTextureValid(ground.maps[MATERIAL_MAP_SPECULAR].texture);
}

void Landscape::DrawSky(Camera3D camera, int width, int height) const {
    const Vector3 forward = Vector3Normalize(Vector3Subtract(camera.target, camera.position));
    const Vector3 right = Vector3Normalize(Vector3CrossProduct(forward, camera.up));
    const Vector3 up = Vector3CrossProduct(right, forward);
    const float scale = std::tan(camera.fovy * DEG2RAD * 0.5f);
    const Vector3 rayRight = Vector3Scale(right, scale * width / height);
    const Vector3 rayUp = Vector3Scale(up, scale);
    SetShaderValue(sky, skyForward, &forward, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky, skyRight, &rayRight, SHADER_UNIFORM_VEC3);
    SetShaderValue(sky, skyUp, &rayUp, SHADER_UNIFORM_VEC3);
    BeginShaderMode(sky);
    const Texture2D mask = IsTextureValid(cirrus) && look.cloudOpacity > 0 ? cirrus :
                           Texture2D{rlGetTextureIdDefault(),1,1,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    DrawTexturePro(mask,{0,0,static_cast<float>(mask.width),static_cast<float>(mask.height)}, {0,0,static_cast<float>(width),static_cast<float>(height)}, {}, 0, WHITE);
    EndShaderMode();
}

void Landscape::SetMassifYaw(float clockwiseDegrees) {
    massifYaw = clockwiseDegrees;
    if (massifYaw == 0) {
        massifTransform = MatrixIdentity();
        return;
    }
    massifTransform = MatrixRotateY(-massifYaw*DEG2RAD);
    const Vector3 center = geometry->massifCenter;
    const Vector3 offset = Vector3Subtract(center,Vector3Transform(center,massifTransform));
    massifTransform.m12 = offset.x;
    massifTransform.m14 = offset.z;
}

void Landscape::DrawScenery(Camera3D camera, bool includeGrass) const {
    SetShaderValue(scenery.shader,sceneryHaze,&look.mountainHaze,SHADER_UNIFORM_FLOAT);
    auto& diffuse = scenery.maps[MATERIAL_MAP_DIFFUSE].texture;
    auto& mask = scenery.maps[MATERIAL_MAP_SPECULAR].texture;
    const auto previous = diffuse;
    const auto previousMask = mask;
    int style = 2;
    SetShaderValue(scenery.shader,sceneryBake,&style,SHADER_UNIFORM_INT);
    Vector4 tone = importedTone;
    tone.y = look.importedSnow;
    tone.z = look.importedRock;
    const Vector4 snow{look.snowline,look.snowSoftness,snowBias,snowRetention};
    const Vector3 tint = Vector3Subtract(look.massifRock,{0.392156869f,0.384313732f,0.360784322f});
    const Vector3 highlight = Vector3Scale(newSnowHighlight,look.importedSnow);
    const Vector3 shade = Vector3Scale(newSnowShade,look.importedSnow*(1+importedTone.x));
    SetShaderValue(scenery.shader,sceneryTone,&tone,SHADER_UNIFORM_VEC4);
    SetShaderValue(scenery.shader,sceneryShade,&importedShade,SHADER_UNIFORM_VEC3);
    const Vector3 noFoothillTint{};
    SetShaderValue(scenery.shader,sceneryStone,&noFoothillTint,SHADER_UNIFORM_VEC3);
    SetShaderValue(scenery.shader,sceneryHighlight,&importedHighlight,SHADER_UNIFORM_VEC3);
    SetShaderValue(scenery.shader,snowControlsLoc,&snow,SHADER_UNIFORM_VEC4);
    SetShaderValue(scenery.shader,massifRockLoc,&tint,SHADER_UNIFORM_VEC3);
    SetShaderValue(scenery.shader,snowHighlightLoc,&highlight,SHADER_UNIFORM_VEC3);
    SetShaderValue(scenery.shader,snowShadeLoc,&shade,SHADER_UNIFORM_VEC3);
    diffuse = externalMassif;
    mask = snowMask;
    Matrix mountainModel = MatrixIdentity();
    Vector3 plumeCenter = geometry->plumePosition;
    if (massifYaw != 0) {
        mountainModel = massifTransform;
        plumeCenter = Vector3Transform(plumeCenter,mountainModel);
    }
    DrawMesh(geometry->massif,scenery,mountainModel);
    mask = previousMask;
    style = 3;
    SetShaderValue(scenery.shader,sceneryBake,&style,SHADER_UNIFORM_INT);
    SetShaderValue(scenery.shader,sceneryStone,&importedStone,SHADER_UNIFORM_VEC3);
    SetShaderValue(scenery.shader,sceneryHaze,&look.foothillHaze,SHADER_UNIFORM_FLOAT);
    diffuse = externalWest;
    mask = ridgeMask;
    constexpr float biases[]{0.86f,1.14f,0.94f,1.23f,0.72f,1.03f};
    for (size_t i=0;i<geometry->ridges.size();++i) {
        const auto& ridge = geometry->ridges[i];
        if (!ridge.vertexCount) continue;
        SetShaderValue(scenery.shader,ridgeBiasLoc,&biases[i],SHADER_UNIFORM_FLOAT);
        DrawMesh(ridge,scenery,MatrixIdentity());
    }
    mask = previousMask;
    diffuse = previous;
    SetShaderValue(bark.shader,barkEye,&camera.position,SHADER_UNIFORM_VEC3);
    const Mesh& trunks = flickerForest ? flickerForest->trunks : geometry->trunks;
    const Mesh& cards = flickerForest ? flickerForest->cards : geometry->treeCards;
    const Mesh& foliage = flickerForest ? flickerForest->foliage : geometry->foliage;
    if (trunks.vertexCount) DrawMesh(trunks,bark,MatrixIdentity());
    SetShaderValue(cutout,cutoutEye,&camera.position,SHADER_UNIFORM_VEC3);
    const int reflected = includeGrass ? 0 : 1;
    SetShaderValue(stones.shader,stoneEye,&camera.position,SHADER_UNIFORM_VEC3);
    SetShaderValue(stones.shader,stoneClip,&reflected,SHADER_UNIFORM_INT);
    if (geometry->rocks.vertexCount) DrawMesh(geometry->rocks,stones,MatrixIdentity());
    const std::array meshes{cards,foliage,geometry->grass};
    rlDrawRenderBatchActive();
    rlDisableBackfaceCulling();
    const Vector3 forestTint = Vector3Scale(look.forest,look.forestBrightness);
    const Vector3 grassTint = Vector3Scale(look.grass,look.grassBrightness);
    SetShaderValue(cutout,cutoutTint,&forestTint,SHADER_UNIFORM_VEC3);
    for (size_t i = 0; i < (includeGrass ? meshes.size() : meshes.size()-1); ++i) {
        const int grass = i == 2;
        SetShaderValue(cutout,grassDraw,&grass,SHADER_UNIFORM_INT);
        if (grass) SetShaderValue(cutout,cutoutTint,&grassTint,SHADER_UNIFORM_VEC3);
        Material material = vegetation[i];
        material.shader = cutout;
        if (grass) material.maps[MATERIAL_MAP_SPECULAR].texture = geometry->shadows;
        if (meshes[i].vertexCount) DrawMesh(meshes[i],material,MatrixIdentity());
        if (grass) material.maps[MATERIAL_MAP_SPECULAR].texture = {};
    }
    rlEnableBackfaceCulling();
    DrawBillboardRec(camera, plume, {0,0,static_cast<float>(plume.width),static_cast<float>(plume.height)},
                     plumeCenter,{125.0f*look.plumeLength,17.0f},Fade(WHITE,look.plume));
    rlDrawRenderBatchActive();
}

void Landscape::RenderReflection(Camera3D camera) const {
    camera.position.y = -camera.position.y;
    camera.target.y = -camera.target.y;
    // The lake samples the reflected view with Y flipped.
    camera.up.x = -camera.up.x;
    camera.up.z = -camera.up.z;
    BeginTextureMode(reflectionHeadroom ? extendedReflection : reflection);
    ClearBackground({176, 212, 235, 255});
    DrawSky(camera, reflectionWidth, reflectionHeight);
    BeginMode3D(camera);
    SetShaderValue(scenery.shader, sceneryEye, &camera.position, SHADER_UNIFORM_VEC3);
    const int clip = 1;
    SetShaderValue(ground.shader,reflectedGround,&clip,SHADER_UNIFORM_INT);
    SetShaderValue(ground.shader,groundEye,&camera.position,SHADER_UNIFORM_VEC3);
    DrawMesh(geometry->meadow,ground,MatrixIdentity());
    DrawScenery(camera,false);
    EndMode3D();
    EndTextureMode();
}

bool Landscape::SetReflectionHeadroom(bool enabled) {
    if (enabled == reflectionHeadroom) return true;
    if (enabled && !extendedReflection.id) {
        extendedReflection = LoadCameraTarget(reflectionWidth,reflectionHeight,true);
        if (!IsRenderTextureValid(extendedReflection)) return false;
        SetTextureFilter(extendedReflection.texture,TEXTURE_FILTER_BILINEAR);
        SetTextureWrap(extendedReflection.texture,TEXTURE_WRAP_CLAMP);
    }
    lake.maps[MATERIAL_MAP_DIFFUSE].texture = enabled ? extendedReflection.texture : reflection.texture;
    reflectionHeadroom = enabled;
    const int flag = enabled;
    SetShaderValue(scenery.shader,sceneryHeadroom,&flag,SHADER_UNIFORM_INT);
    return true;
}

void Landscape::Draw(Camera3D camera, int width, int height) const {
    if (width == 0) {
        width = GetRenderWidth();
        height = GetRenderHeight();
    }
    const Vector2 invSize{1.0f/width,1.0f/height};
    SetShaderValue(lake.shader,framebufferSize,&invSize,SHADER_UNIFORM_VEC2);
    DrawSky(camera, width, height);
    BeginMode3D(camera);
    SetShaderValue(scenery.shader, sceneryEye, &camera.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(ground.shader, groundEye, &camera.position, SHADER_UNIFORM_VEC3);
    const int clip = 0;
    SetShaderValue(ground.shader,reflectedGround,&clip,SHADER_UNIFORM_INT);
    DrawMesh(geometry->meadow, ground, MatrixIdentity());
    DrawScenery(camera,true);
    SetShaderValue(lake.shader, waterEye, &camera.position, SHADER_UNIFORM_VEC3);
    BeginBlendMode(BLEND_ALPHA);
    DrawMesh(geometry->water, lake, MatrixIdentity());
    EndBlendMode();
    EndMode3D();
}
