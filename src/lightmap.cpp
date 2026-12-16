#include "lightmap.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core.h"
#include "log.h"
#include "material.h"
#include <ITexture.h>
#include <IVideoDriver.h>

#define STB_RECT_PACK_IMPLEMENTATION
#include "stb_rect_pack.h"

namespace
{

  const f32 DEG2RAD = 0.017453292519943295f;
  const f32 LM_PAD = 2.0f;  // texel padding between triangles
  const f32 LM_BIAS_TEXELS = 2.0f; // shadow ray offset, in texels
  const f32 LM_EPS = 0.0001f; // degenerate test
  const f32 LM_PI = 3.141592653589793f;
  const f32 LM_INV_PI = 0.3183098861837907f;
  const u32 LM_NO_TRI = 0xFFFFFFFFu;
  const int LM_MAX_LEAF = 4;  // max triangles per BVH leaf

  // Sampling target: bake radiance per lightmap texel (texture atlas) or per vertex (colors).
  enum LMMode
  {
    LM_TEXTURE,
    LM_VERTEX
  };

  struct LMLight
  {
    E_LIGHT_TYPE type;
    vector3df position;   // world
    vector3df direction;  // world, normalized
    SColorf diffuse;
    vector3df attenuation;
    f32 cosInner, cosOuter, falloff;
    bool castShadow;
  };

  struct LMTri
  {
    vector3df a, b, c; // world corners
    vector3df vn[3];   // world vertex normals, normalized (vertex bake)
    vector3df normal;  // world, normalized
    int plane;         // dominant axis of the normal
    int uMin, vMin, uMax, vMax; // texel rect (padded, inclusive)
    int atlasX, atlasY;         // position in the atlas
    SMeshBufferLightMap *dst;   // target buffer
    u32 firstVertex;            // first vertex of this triangle in dst
    vector3df centroid;         // world centroid (radiosity source)
    f32 area;                   // world area (radiosity source)
    SColorf diffuse;            // material diffuse color (reflectance base)
    video::ITexture *tex0;      // diffuse texture, may be NULL
    SColorf albedo;             // reflectance used for bounces
    core::array<SColorf> samples; // per-sample radiance (texels or 3 vertex colors)
    core::array<u8> covered;      // texture mode: 1 if the sample is inside the triangle
    int chart;                    // texture mode: owner chart index, -1 for vertex mode
  };

  // One shared lightmap atlas chart for a connected set of coplanar triangles. Sharing a
  // chart across triangles removes the per-triangle seams that separate charts introduce.
  struct LMChart
  {
    int plane;
    vector3df normal;
    vector3df point;
    int uMin, vMin, uMax, vMax;
    int atlasX, atlasY;
    core::array<SColorf> samples;
    core::array<u8> covered;
    core::array<u32> triIndices;
  };

  struct LMNodePart
  {
    IMeshSceneNode *node;
    SMesh *newMesh;
    bool lightmapped;
  };

  struct LMNodeInfo
  {
    core::aabbox3df box;
    int n0, n1;       // child node indices, -1 for leaf
    int start, count; // leaf: triangle range in order
  };

  struct LMRef
  {
    u32 index;
    f32 centroid;
  };

  struct LMBvh
  {
    core::array<LMNodeInfo> nodes;
    core::array<u32> order;
    const core::array<LMTri> *tris;
  };

  inline f32 Axis(const vector3df &v, int a)
  {
    return a == 0 ? v.X : (a == 1 ? v.Y : v.Z);
  }

  inline void SetAxis(vector3df &v, int a, f32 x)
  {
    if (a == 0)
      v.X = x;
    else if (a == 1)
      v.Y = x;
    else
      v.Z = x;
  }

  inline void GetPlaneAxes(int plane, int &axisU, int &axisV, int &axisW)
  {
    if (plane == 0) { axisU = 1; axisV = 2; axisW = 0; } // normal ~X
    else if (plane == 1) { axisU = 0; axisV = 2; axisW = 1; } // normal ~Y
    else { axisU = 0; axisV = 1; axisW = 2; } // normal ~Z
  }

  inline void PlaneCoord(const vector3df &p, int axisU, int axisV, f32 &u, f32 &v)
  {
    u = Axis(p, axisU);
    v = Axis(p, axisV);
  }

  struct LMVertexRef
  {
    const S3DVertex *v1;
    const S3DVertex2TCoords *v2;

    vector3df Pos(u16 i) const { return v2 ? v2[i].Pos : v1[i].Pos; }
    vector3df Normal(u16 i) const { return v2 ? v2[i].Normal : v1[i].Normal; }
    SColor Color(u16 i) const { return v2 ? v2[i].Color : v1[i].Color; }
    vector2df TCoords(u16 i) const { return v2 ? v2[i].TCoords : v1[i].TCoords; }
    vector2df TCoords2(u16 i) const { return v2 ? v2[i].TCoords2 : vector2df(0.f, 0.f); }
  };

  int CmpX(const void *pa, const void *pb)
  {
    const LMRef *a = (const LMRef *)pa;
    const LMRef *b = (const LMRef *)pb;
    return a->centroid < b->centroid ? -1 : (a->centroid > b->centroid ? 1 : 0);
  }

  int CmpY(const void *pa, const void *pb)
  {
    const LMRef *a = (const LMRef *)pa;
    const LMRef *b = (const LMRef *)pb;
    return a->centroid < b->centroid ? -1 : (a->centroid > b->centroid ? 1 : 0);
  }

  int CmpZ(const void *pa, const void *pb)
  {
    const LMRef *a = (const LMRef *)pa;
    const LMRef *b = (const LMRef *)pb;
    return a->centroid < b->centroid ? -1 : (a->centroid > b->centroid ? 1 : 0);
  }

  int BvhBuildIndex(LMBvh &bvh, core::array<LMRef> &pool, int begin, int end)
  {
    const int count = end - begin;
    LMNodeInfo node;
    node.start = begin;
    node.count = count;
    node.n0 = -1;
    node.n1 = -1;
    {
      const LMTri &t0 = (*bvh.tris)[bvh.order[begin]];
      aabbox3df box(t0.a, t0.a);
      for (int i = begin; i < end; ++i)
      {
        const LMTri &t = (*bvh.tris)[bvh.order[i]];
        box.addInternalPoint(t.a);
        box.addInternalPoint(t.b);
        box.addInternalPoint(t.c);
      }
      node.box = box;
    }
    const int index = (int)bvh.nodes.size();
    bvh.nodes.push_back(node);
    if (count <= LM_MAX_LEAF)
      return index;
    const vector3df ext = node.box.getExtent();
    int axis = 0;
    if (ext.Y > ext.X)
      axis = 1;
    if (Axis(ext, 2) > Axis(ext, axis))
      axis = 2;
    pool.set_used(count);
    for (int i = 0; i < count; ++i)
    {
      const LMTri &t = (*bvh.tris)[bvh.order[begin + i]];
      const vector3df c = (t.a + t.b + t.c) / 3.f;
      pool[i].index = bvh.order[begin + i];
      pool[i].centroid = Axis(c, axis);
    }
    qsort(pool.pointer(), (size_t)count, sizeof(LMRef), axis == 0 ? CmpX : (axis == 1 ? CmpY : CmpZ));
    for (int i = 0; i < count; ++i)
      bvh.order[begin + i] = pool[i].index;
    const int mid = begin + count / 2;
    const int l = BvhBuildIndex(bvh, pool, begin, mid);
    const int r = BvhBuildIndex(bvh, pool, mid, end);
    bvh.nodes[index].n0 = l;
    bvh.nodes[index].n1 = r;
    return index;
  }

  bool BvhOccluded(const LMBvh &bvh, u32 selfTri, const core::line3df &line, u32 ignoreTri = LM_NO_TRI)
  {
    const vector3df vec = line.getVector(); // direction from origin toward the light
    int stack[256];
    int sp = 0;
    stack[sp++] = 0;
    while (sp)
    {
      const int idx = stack[--sp];
      const LMNodeInfo &node = bvh.nodes[idx];
      if (!node.box.intersectsWithLine(line))
        continue;
      if (node.n0 < 0)
      {
        for (int i = 0; i < node.count; ++i)
        {
          const u32 t = bvh.order[node.start + i];
          if (t == selfTri || t == ignoreTri)
            continue;
          const LMTri &tri = (*bvh.tris)[t];
          if (vec.dotProduct(tri.normal) <= 0.f)
            continue; // backfacing occluder
          vector3df out;
          const triangle3df tri3(tri.a, tri.b, tri.c);
          if (tri3.getIntersectionWithLimitedLine(line, out))
            return true;
        }
      }
      else
      {
        stack[sp++] = node.n0;
        stack[sp++] = node.n1;
      }
    }
    return false;
  }

  void CollectNodes(ISceneNode *root, core::array<LMNodePart> &parts, core::array<LMLight> &lights)
  {
    if (!root)
      root = _Device()->getSceneManager()->getRootSceneNode();
    const ISceneNodeList &children = root->getChildren();
    for (ISceneNodeList::ConstIterator it = children.begin(); it != children.end(); ++it)
    {
      ISceneNode *n = *it;
      const ESCENE_NODE_TYPE type = n->getType();
      if (type == ESNT_LIGHT)
      {
        ILightSceneNode *ln = (ILightSceneNode *)n;
        const SLight &ld = ln->getLightData();
        LMLight l;
        l.type = ln->getLightType();
        l.diffuse = ld.DiffuseColor;
        l.attenuation = ld.Attenuation;
        l.falloff = ld.Falloff;
        l.castShadow = ld.CastShadows;
        l.cosInner = cosf(ld.InnerCone * DEG2RAD);
        l.cosOuter = cosf(ld.OuterCone * DEG2RAD);
        l.position = n->getAbsolutePosition();
        vector3df dir(0.f, 0.f, 1.f);
        n->getAbsoluteTransformation().rotateVect(dir);
        l.direction = dir.normalize();
        lights.push_back(l);
      }
      else if (type == ESNT_MESH || type == ESNT_OCTREE)
      {
        IMeshSceneNode *mn = (IMeshSceneNode *)n;
        if (mn->getMesh())
        {
          LMNodePart part;
          part.node = mn;
          part.newMesh = new SMesh();
          part.lightmapped = false;
          parts.push_back(part);
        }
      }
      CollectNodes(n, parts, lights);
    }
  }

  inline bool SamePoint(const vector3df &a, const vector3df &b)
  {
    const f32 dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= 1e-8f;
  }

  // Adjacent coplanar triangles can meet along a full edge, or a long edge can span
  // several collinear sub-edges (T-junctions) from the neighboring triangulation.
  // Treat any positive-length overlap of collinear edges as a shared edge so such
  // triangles still end up in the same lightmap chart.
  bool TrisShareEdge(const LMTri &a, const LMTri &b)
  {
    const vector3df pa[3] = { a.a, a.b, a.c };
    const vector3df pb[3] = { b.a, b.b, b.c };
    int shared = 0;
    for (int i = 0; i < 3; ++i)
    {
      for (int j = 0; j < 3; ++j)
      {
        if (SamePoint(pa[i], pb[j]))
        {
          ++shared;
          break;
        }
      }
    }
    if (shared >= 2)
      return true;

    const f32 eps = 0.0001f;
    for (int i = 0; i < 3; ++i)
    {
      const vector3df a0 = pa[i];
      vector3df au = pa[(i + 1) % 3] - a0;
      const f32 alen = au.getLength();
      if (alen <= eps)
        continue;
      au /= alen;
      for (int j = 0; j < 3; ++j)
      {
        const vector3df w0 = pb[j] - a0;
        const vector3df w1 = pb[(j + 1) % 3] - a0;
        if (w0.crossProduct(au).getLength() > eps || w1.crossProduct(au).getLength() > eps)
          continue;
        const f32 t0 = w0.dotProduct(au);
        const f32 t1 = w1.dotProduct(au);
        const f32 tMin = t0 < t1 ? t0 : t1;
        const f32 tMax = t0 > t1 ? t0 : t1;
        const f32 lo = tMin > 0.f ? tMin : 0.f;
        const f32 hi = tMax < alen ? tMax : alen;
        if (hi - lo > eps)
          return true;
      }
    }
    return false;
  }

  bool TrisCoplanar(const LMTri &a, const LMTri &b)
  {
    if (a.normal.dotProduct(b.normal) < 0.999f)
      return false;
    const vector3df d = a.a - b.a;
    return fabsf(d.dotProduct(a.normal)) <= 0.001f;
  }

  void BakeNode(LMNodePart &part, f32 density, LMMode mode, core::array<LMTri> &tris,
                core::array<LMChart> &charts)
  {
    IMesh *src = part.node->getMesh();
    const core::matrix4 &abs = part.node->getAbsoluteTransformation();
    for (u32 i = 0; i < src->getMeshBufferCount(); ++i)
    {
      IMeshBuffer *mb = src->getMeshBuffer(i);
      const video::SMaterial &nodeMat = part.node->getMaterial(i);
      const video::E_VERTEX_TYPE vtype = mb->getVertexType();
      const bool bake =
          (vtype == EVT_STANDARD || vtype == EVT_2TCOORDS) && mb->getIndexType() == EIT_16BIT &&
          mb->getPrimitiveType() == EPT_TRIANGLES && mb->getIndexCount() >= 3 &&
          mb->getIndexCount() <= 65535 && mb->getVertexCount() >= 3 && !nodeMat.isTransparent();
      if (!bake)
      {
        part.newMesh->addMeshBuffer(mb); // keep a reference to the source buffer
        continue;
      }
      LMVertexRef verts;
      verts.v1 = (vtype == EVT_STANDARD) ? (const S3DVertex *)mb->getVertices() : NULL;
      verts.v2 = (vtype == EVT_2TCOORDS) ? (const S3DVertex2TCoords *)mb->getVertices() : NULL;
      const u16 *idx = mb->getIndices();
      SMeshBufferLightMap *dst = new SMeshBufferLightMap();
      dst->getMaterial() = nodeMat;
      part.newMesh->addMeshBuffer(dst);
      dst->drop();
      const u32 triCount = mb->getIndexCount() / 3;
      core::array<u32> bufferTris;
      for (u32 t = 0; t < triCount; ++t)
      {
        const u16 i0 = idx[t * 3 + 0];
        const u16 i1 = idx[t * 3 + 1];
        const u16 i2 = idx[t * 3 + 2];
        vector3df a = verts.Pos(i0);
        vector3df b = verts.Pos(i1);
        vector3df c = verts.Pos(i2);
        abs.transformVect(a);
        abs.transformVect(b);
        abs.transformVect(c);
        vector3df n = (b - a).crossProduct(c - a);
        const f32 len = n.getLength();
        if (len < LM_EPS)
          continue; // degenerate triangle
        n /= len;
        int plane;
        const f32 ax = fabsf(n.X), ay = fabsf(n.Y), az = fabsf(n.Z);
        if (ax >= ay && ax >= az)
          plane = 0;
        else if (ay >= az)
          plane = 1;
        else
          plane = 2;
        const u32 first = (u32)dst->Vertices.size();
        vector3df wn[3];
        for (int k = 0; k < 3; ++k)
        {
          const u16 vi = idx[t * 3 + k];
          S3DVertex2TCoords nv;
          nv.Pos = verts.Pos(vi);
          nv.Normal = verts.Normal(vi);
          nv.Color = verts.Color(vi);
          nv.TCoords = verts.TCoords(vi);
          nv.TCoords2 = verts.TCoords2(vi);
          dst->Vertices.push_back(nv);
          vector3df wNormal = verts.Normal(vi);
          abs.rotateVect(wNormal);
          const f32 nl = wNormal.getLength();
          if (nl < LM_EPS || mode != LM_VERTEX)
            wn[k] = n;
          else
            wn[k] = wNormal / nl;
        }
        dst->Indices.push_back((u16)first);
        dst->Indices.push_back((u16)(first + 1));
        dst->Indices.push_back((u16)(first + 2));
        LMTri tri;
        tri.a = a;
        tri.b = b;
        tri.c = c;
        tri.vn[0] = wn[0];
        tri.vn[1] = wn[1];
        tri.vn[2] = wn[2];
        tri.normal = n;
        tri.plane = plane;
        tri.uMin = 0;
        tri.vMin = 0;
        tri.uMax = 0;
        tri.vMax = 0;
        tri.atlasX = 0;
        tri.atlasY = 0;
        tri.dst = dst;
        tri.firstVertex = first;
        tri.centroid = (a + b + c) / 3.f;
        tri.area = len * 0.5f;
        tri.diffuse = nodeMat.DiffuseColor;
        tri.tex0 = nodeMat.getTexture(0);
        tri.albedo = nodeMat.DiffuseColor;
        tri.chart = -1;
        bufferTris.push_back(tris.size());
        tris.push_back(tri);
        part.lightmapped = true;
      }

      if (mode == LM_TEXTURE && bufferTris.size() > 0)
      {
        const u32 n = bufferTris.size();
        core::array<u8> assigned;
        assigned.set_used(n);
        for (u32 k = 0; k < n; ++k)
          assigned[k] = 0;
        for (u32 seed = 0; seed < n; ++seed)
        {
          if (assigned[seed])
            continue;
          core::array<u32> members;
          members.push_back(seed);
          assigned[seed] = 1;
          u32 head = 0;
          while (head < members.size())
          {
            const u32 cur = members[head++];
            const LMTri &curTri = tris[bufferTris[cur]];
            for (u32 other = 0; other < n; ++other)
            {
              if (assigned[other])
                continue;
              const LMTri &otherTri = tris[bufferTris[other]];
              if (!TrisCoplanar(curTri, otherTri))
                continue;
              if (!TrisShareEdge(curTri, otherTri))
                continue;
              assigned[other] = 1;
              members.push_back(other);
            }
          }
          LMChart chart;
          chart.plane = tris[bufferTris[members[0]]].plane;
          chart.normal = tris[bufferTris[members[0]]].normal;
          chart.point = tris[bufferTris[members[0]]].a;
          chart.atlasX = 0;
          chart.atlasY = 0;
          int axisU, axisV, axisW;
          GetPlaneAxes(chart.plane, axisU, axisV, axisW);
          f32 loU = 0.f, loV = 0.f, hiU = 0.f, hiV = 0.f;
          bool firstCorner = true;
          const u32 chartIndex = charts.size();
          for (u32 m = 0; m < members.size(); ++m)
          {
            const u32 triIndex = bufferTris[members[m]];
            LMTri &tri = tris[triIndex];
            tri.chart = (int)chartIndex;
            chart.triIndices.push_back(triIndex);
            const vector3df corners[3] = { tri.a, tri.b, tri.c };
            for (int k = 0; k < 3; ++k)
            {
              f32 u, v;
              PlaneCoord(corners[k], axisU, axisV, u, v);
              if (firstCorner)
              {
                loU = hiU = u;
                loV = hiV = v;
                firstCorner = false;
              }
              else
              {
                if (u < loU) loU = u;
                if (u > hiU) hiU = u;
                if (v < loV) loV = v;
                if (v > hiV) hiV = v;
              }
            }
          }
          chart.uMin = (int)floorf(loU * density) - (int)LM_PAD;
          chart.uMax = (int)floorf(hiU * density) + (int)LM_PAD;
          chart.vMin = (int)floorf(loV * density) - (int)LM_PAD;
          chart.vMax = (int)floorf(hiV * density) + (int)LM_PAD;
          if (chart.uMax < chart.uMin) chart.uMax = chart.uMin;
          if (chart.vMax < chart.vMin) chart.vMax = chart.vMin;
          charts.push_back(chart);
        }
      }
      dst->recalculateBoundingBox();
    }
    part.newMesh->recalculateBoundingBox();
  }

  bool PackCharts(core::array<LMChart> &charts, int maxAtlasSize, u32 &atlasSize)
  {
    const u32 n = charts.size();
    u64 totalArea = 0;
    for (u32 i = 0; i < n; ++i)
    {
      const u32 w = (u32)(charts[i].uMax - charts[i].uMin + 1);
      const u32 h = (u32)(charts[i].vMax - charts[i].vMin + 1);
      totalArea += (u64)w * (u64)h;
    }
    if (totalArea == 0)
      return false;
    u32 size = 8;
    {
      f64 need = sqrt((f64)totalArea * 1.5);
      while ((f64)size < need)
        size <<= 1;
    }
    for (;;)
    {
      if ((int)size > maxAtlasSize || size > 65535)
        return false;
      stbrp_context ctx;
      stbrp_node *nodes = new stbrp_node[size];
      stbrp_rect *rects = new stbrp_rect[n];
      for (u32 i = 0; i < n; ++i)
      {
        const u32 w = (u32)(charts[i].uMax - charts[i].uMin + 1);
        const u32 h = (u32)(charts[i].vMax - charts[i].vMin + 1);
        if (w > 65534 || h > 65534)
        {
          delete[] rects;
          delete[] nodes;
          return false;
        }
        rects[i].id = (int)i;
        rects[i].w = (stbrp_coord)w;
        rects[i].h = (stbrp_coord)h;
        rects[i].x = 0;
        rects[i].y = 0;
        rects[i].was_packed = 0;
      }
      stbrp_init_target(&ctx, size, size, nodes, (int)size);
      stbrp_setup_allow_out_of_mem(&ctx, 1);
      stbrp_pack_rects(&ctx, rects, (int)n);
      bool all = true;
      for (u32 i = 0; i < n; ++i)
      {
        if (!rects[i].was_packed)
        {
          all = false;
          break;
        }
      }
      if (all)
      {
        for (u32 i = 0; i < n; ++i)
        {
          charts[i].atlasX = rects[i].x;
          charts[i].atlasY = rects[i].y;
        }
        delete[] rects;
        delete[] nodes;
        atlasSize = size;
        return true;
      }
      delete[] rects;
      delete[] nodes;
      size <<= 1;
    }
  }

  SColorf ShadePoint(const vector3df &p, const vector3df &n, const vector3df &fn, const core::array<LMLight> &lights,
                     const LMBvh &bvh, u32 selfTri, f32 dirMaxDist, f32 bias)
  {
    SColorf c;
    c.r = c.g = c.b = 0.f;
    for (u32 li = 0; li < lights.size(); ++li)
    {
      const LMLight &l = lights[li];
      vector3df rayDir;
      f32 rayDist;
      f32 ndl;
      if (l.type == ELT_DIRECTIONAL)
      {
        rayDir = -l.direction;
        rayDist = dirMaxDist;
        ndl = n.dotProduct(rayDir);
      }
      else
      {
        rayDir = l.position - p;
        rayDist = rayDir.getLength();
        if (rayDist < LM_EPS)
          continue;
        rayDir /= rayDist;
        ndl = n.dotProduct(rayDir);
      }
      if (ndl <= 0.f)
        continue;
      f32 factor = ndl;
      if (l.type == ELT_POINT || l.type == ELT_SPOT)
      {
        const f32 denom = l.attenuation.X + l.attenuation.Y * rayDist + l.attenuation.Z * rayDist * rayDist;
        if (denom > LM_EPS)
          factor = ndl / denom;
      }
      if (l.type == ELT_SPOT)
      {
        const f32 cosSpot = (p - l.position).dotProduct(l.direction) / rayDist;
        if (cosSpot < l.cosOuter)
          continue;
        f32 t = 1.f;
        if (l.cosInner > l.cosOuter)
        {
          t = (cosSpot - l.cosOuter) / (l.cosInner - l.cosOuter);
          if (t > 1.f)
            t = 1.f;
          if (t < 0.f)
            t = 0.f;
          if (l.falloff != 1.f)
            t = powf(t, l.falloff);
        }
        factor *= t;
      }
      if (l.castShadow)
      {
        const vector3df origin = p + fn * bias;
        const vector3df end = origin + rayDir * rayDist;
        if (BvhOccluded(bvh, selfTri, core::line3df(origin, end)))
          continue;
      }
      c.r += l.diffuse.r * factor;
      c.g += l.diffuse.g * factor;
      c.b += l.diffuse.b * factor;
    }
    return c;
  }

  vector3df TexelPoint(int plane, const vector3df &normal, const vector3df &point, int tx, int ty, f32 density)
  {
    int axisU, axisV, axisW;
    GetPlaneAxes(plane, axisU, axisV, axisW);
    const f32 uw = ((f32)tx + 0.5f) / density;
    const f32 vw = ((f32)ty + 0.5f) / density;
    const f32 nd = normal.dotProduct(point);
    vector3df p;
    SetAxis(p, axisU, uw);
    SetAxis(p, axisV, vw);
    SetAxis(p, axisW,
            (nd - Axis(normal, axisU) * uw - Axis(normal, axisV) * vw) / Axis(normal, axisW));
    return p;
  }

  void AddClamp(SColorf &cell, const SColorf &delta)
  {
    cell.r += delta.r;
    cell.g += delta.g;
    cell.b += delta.b;
    if (cell.r > 1.f) cell.r = 1.f;
    if (cell.g > 1.f) cell.g = 1.f;
    if (cell.b > 1.f) cell.b = 1.f;
    if (cell.r < 0.f) cell.r = 0.f;
    if (cell.g < 0.f) cell.g = 0.f;
    if (cell.b < 0.f) cell.b = 0.f;
  }

  inline SColor LMColor(const SColorf &c)
  {
    f32 r = c.r, g = c.g, b = c.b;
    if (r > 1.f) r = 1.f;
    if (r < 0.f) r = 0.f;
    if (g > 1.f) g = 1.f;
    if (g < 0.f) g = 0.f;
    if (b > 1.f) b = 1.f;
    if (b < 0.f) b = 0.f;
    return SColor(255, (u32)(r * 255.f), (u32)(g * 255.f), (u32)(b * 255.f));
  }

  // Returns true if the center of atlas texel (tx, ty) lies inside the triangle's footprint
  // when the triangle is projected onto its dominant plane. The barycentric test runs in
  // double precision so scenes with large world coordinates do not flip texels at edges.
  bool LMTexelCovered(const LMTri &tri, int tx, int ty, f32 density)
  {
    int axisU, axisV, axisW;
    GetPlaneAxes(tri.plane, axisU, axisV, axisW);
    f32 au, av, bu, bv, cu, cv;
    PlaneCoord(tri.a, axisU, axisV, au, av);
    PlaneCoord(tri.b, axisU, axisV, bu, bv);
    PlaneCoord(tri.c, axisU, axisV, cu, cv);
    const f64 ax = (f64)au * (f64)density, ay = (f64)av * (f64)density;
    const f64 bx = (f64)bu * (f64)density, by = (f64)bv * (f64)density;
    const f64 cx = (f64)cu * (f64)density, cy = (f64)cv * (f64)density;
    const f64 px = (f64)tx + 0.5, py = (f64)ty + 0.5;
    const f64 v0x = bx - ax, v0y = by - ay;
    const f64 v1x = cx - ax, v1y = cy - ay;
    const f64 v2x = px - ax, v2y = py - ay;
    const f64 d00 = v0x * v0x + v0y * v0y;
    const f64 d01 = v0x * v1x + v0y * v1y;
    const f64 d11 = v1x * v1x + v1y * v1y;
    const f64 d20 = v2x * v0x + v2y * v0y;
    const f64 d21 = v2x * v1x + v2y * v1y;
    const f64 denom = d00 * d11 - d01 * d01;
    if (denom <= 0.0)
      return false;
    const f64 inv = 1.0 / denom;
    const f64 v = (d11 * d20 - d01 * d21) * inv;
    const f64 w = (d00 * d21 - d01 * d20) * inv;
    const f64 eps = 0.05; // texel units, tolerance for float rounding
    return v >= -eps && w >= -eps && v + w <= 1.0 + eps;
  }

  // Standard chart padding fix: the atlas texels around each chart are never baked by the
  // radiance solver (they are far enough from the surface to land inside neighbor geometry or
  // shadow), so they are dilated here from the nearest baked texel. This makes bilinear
  // filtering at chart edges sample the surface's own lighting instead of dark seams.
  void LMDilateCharts(core::array<LMChart> &charts)
  {
    for (u32 ti = 0; ti < charts.size(); ++ti)
    {
      LMChart &chart = charts[ti];
      const u32 w = (u32)(chart.uMax - chart.uMin + 1);
      const u32 h = (u32)(chart.vMax - chart.vMin + 1);
      bool changed;
      do
      {
        changed = false;
        for (u32 y = 0; y < h; ++y)
        {
          for (u32 x = 0; x < w; ++x)
          {
            const u32 si = y * w + x;
            if (chart.covered[si])
              continue;
            SColorf c;
            bool found = false;
            for (int dy = -1; dy <= 1 && !found; ++dy)
            {
              const int ny = (int)y + dy;
              if (ny < 0 || ny >= (int)h)
                continue;
              for (int dx = -1; dx <= 1 && !found; ++dx)
              {
                if (dx == 0 && dy == 0)
                  continue;
                const int nx = (int)x + dx;
                if (nx < 0 || nx >= (int)w)
                  continue;
                const u32 nsi = (u32)ny * w + (u32)nx;
                if (chart.covered[nsi])
                {
                  c = chart.samples[nsi];
                  found = true;
                }
              }
            }
            if (found)
            {
              chart.samples[si] = c;
              chart.covered[si] = 1;
              changed = true;
            }
          }
        }
      } while (changed);
    }
  }

  u32 LMSampleCount(const LMTri &tri, LMMode mode)
  {
    if (mode == LM_VERTEX)
      return 3;
    return (u32)((tri.uMax - tri.uMin + 1) * (tri.vMax - tri.vMin + 1));
  }

  void LMSamplePos(const LMTri &tri, LMMode mode, u32 si, f32 density, vector3df &p, vector3df &n)
  {
    if (mode == LM_VERTEX)
    {
      const vector3df corners[3] = { tri.a, tri.b, tri.c };
      // Sample exactly at the corner so shared corners of coplanar triangles get the same
      // colour; offsetting toward each triangle centroid creates visible diagonal seams.
      p = corners[si];
      n = tri.vn[si];
    }
    else
    {
      const u32 w = (u32)(tri.uMax - tri.uMin + 1);
      const int tx = tri.uMin + (int)(si % w);
      const int ty = tri.vMin + (int)(si / w);
      p = TexelPoint(tri.plane, tri.normal, tri.a, tx, ty, density);
      n = tri.normal;
    }
  }

  SColorf LMSampleAverage(const LMTri &tri)
  {
    SColorf s;
    s.r = s.g = s.b = 0.f;
    const u32 n = tri.samples.size();
    u32 count = 0;
    for (u32 i = 0; i < n; ++i)
    {
      if (!tri.covered[i])
        continue;
      s.r += tri.samples[i].r;
      s.g += tri.samples[i].g;
      s.b += tri.samples[i].b;
      ++count;
    }
    if (count)
    {
      s.r /= (f32)count;
      s.g /= (f32)count;
      s.b /= (f32)count;
    }
    return s;
  }

  void LMAssignUVs(core::array<LMTri> &tris, const core::array<LMChart> &charts, f32 density, u32 atlasSize)
  {
    const f32 atlasF = (f32)atlasSize;
    for (u32 ti = 0; ti < tris.size(); ++ti)
    {
      const LMTri &tri = tris[ti];
      if (tri.chart < 0)
        continue;
      const LMChart &chart = charts[(u32)tri.chart];
      const vector3df corners[3] = { tri.a, tri.b, tri.c };
      for (int k = 0; k < 3; ++k)
      {
        int axisU, axisV, axisW;
        GetPlaneAxes(tri.plane, axisU, axisV, axisW);
        f32 u, v;
        PlaneCoord(corners[k], axisU, axisV, u, v);
        S3DVertex2TCoords &vv = tri.dst->Vertices[tri.firstVertex + k];
        vv.TCoords2.X = (u * density - (f32)chart.uMin + (f32)chart.atlasX) / atlasF;
        vv.TCoords2.Y = (v * density - (f32)chart.vMin + (f32)chart.atlasY) / atlasF;
      }
    }
  }

  SColorf SampleTextureAverage(ITexture *tex)
  {
    SColorf avg;
    avg.r = avg.g = avg.b = 1.f;
    if (!tex)
      return avg;
    void *data = tex->lock(ETLM_READ_ONLY);
    if (!data)
      return avg;
    const ECOLOR_FORMAT fmt = tex->getColorFormat();
    const u32 w = tex->getSize().Width;
    const u32 h = tex->getSize().Height;
    const u32 pitch = tex->getPitch();
    u64 sr = 0, sg = 0, sb = 0;
    u64 count = 0;
    for (u32 y = 0; y < h; ++y)
    {
      const u8 *row = (const u8 *)data + (u32)y * pitch;
      switch (fmt)
      {
        case ECF_A8R8G8B8:
          for (u32 x = 0; x < w; ++x)
          {
            const u8 *p = row + (u32)x * 4;
            sr += p[2];
            sg += p[1];
            sb += p[0];
          }
          count += w;
          break;
        case ECF_R8G8B8:
          for (u32 x = 0; x < w; ++x)
          {
            const u8 *p = row + (u32)x * 3;
            sr += p[0];
            sg += p[1];
            sb += p[2];
          }
          count += w;
          break;
        case ECF_R5G6B5:
          for (u32 x = 0; x < w; ++x)
          {
            const u16 v = *(const u16 *)(row + (u32)x * 2);
            sr += (v >> 11) & 31;
            sg += (v >> 5) & 63;
            sb += v & 31;
          }
          count += w;
          break;
        case ECF_A1R5G5B5:
          for (u32 x = 0; x < w; ++x)
          {
            const u16 v = *(const u16 *)(row + (u32)x * 2);
            sr += (v >> 10) & 31;
            sg += (v >> 5) & 31;
            sb += v & 31;
          }
          count += w;
          break;
        default:
          tex->unlock();
          avg.r = avg.g = avg.b = 1.f;
          return avg;
      }
    }
    tex->unlock();
    if (count)
    {
      if (fmt == ECF_R5G6B5)
      {
        avg.r = (f32)(sr / count) / 31.f;
        avg.g = (f32)(sg / count) / 63.f;
        avg.b = (f32)(sb / count) / 31.f;
      }
      else if (fmt == ECF_A1R5G5B5)
      {
        avg.r = (f32)(sr / count) / 31.f;
        avg.g = (f32)(sg / count) / 31.f;
        avg.b = (f32)(sb / count) / 31.f;
      }
      else
      {
        avg.r = (f32)(sr / count) / 255.f;
        avg.g = (f32)(sg / count) / 255.f;
        avg.b = (f32)(sb / count) / 255.f;
      }
    }
    return avg;
  }

  struct LMTextureAvg
  {
    ITexture *tex;
    SColorf avg;
  };

  void ComputeAlbedos(core::array<LMTri> &tris, bool useTextureAlbedo)
  {
    core::array<LMTextureAvg> cache;
    for (u32 i = 0; i < tris.size(); ++i)
    {
      LMTri &tri = tris[i];
      SColorf alb = tri.diffuse;
      if (useTextureAlbedo && tri.tex0)
      {
        SColorf tavg;
        bool found = false;
        for (u32 k = 0; k < cache.size(); ++k)
        {
          if (cache[k].tex == tri.tex0)
          {
            tavg = cache[k].avg;
            found = true;
            break;
          }
        }
        if (!found)
        {
          tavg = SampleTextureAverage(tri.tex0);
          LMTextureAvg e;
          e.tex = tri.tex0;
          e.avg = tavg;
          cache.push_back(e);
        }
        alb.r *= tavg.r;
        alb.g *= tavg.g;
        alb.b *= tavg.b;
      }
      tri.albedo = alb;
    }
  }

  SColorf GatherBounce(const vector3df &p, const vector3df &n, const vector3df &fn, u32 selfTri,
                       const core::array<LMTri> &tris, const core::array<SColorf> &avg,
                       const LMBvh &bvh, f32 bias)
  {
    SColorf out;
    out.r = out.g = out.b = 0.f;
    for (u32 j = 0; j < tris.size(); ++j)
    {
      if (j == selfTri)
        continue;
      const LMTri &src = tris[j];
      // radiosity leaving the source = albedo * accumulated irradiance
      const f32 B = src.albedo.r * avg[j].r, Bg = src.albedo.g * avg[j].g, Bb = src.albedo.b * avg[j].b;
      if (B <= 0.f && Bg <= 0.f && Bb <= 0.f)
        continue;
      const vector3df d = src.centroid - p;
      f32 d2 = d.getLengthSQ();
      const f32 minD2 = src.area * LM_INV_PI; // clamp to avoid the singularity for touching patches
      if (d2 < minD2)
        d2 = minD2;
      const f32 dist = sqrtf(d2);
      const vector3df dir = d / dist;
      const f32 cosi = n.dotProduct(dir);
      if (cosi <= 0.f)
        continue;
      const f32 cosj = src.normal.dotProduct(-dir);
      if (cosj <= 0.f)
        continue;
      const f32 ff = cosi * cosj * src.area / (LM_PI * d2);
      if (ff <= 0.f)
        continue;
      const vector3df origin = p + fn * bias;
      if (BvhOccluded(bvh, selfTri, core::line3df(origin, src.centroid), j))
        continue;
      out.r += B * ff;
      out.g += Bg * ff;
      out.b += Bb * ff;
    }
    return out;
  }

  void DropParts(core::array<LMNodePart> &parts)
  {
    for (u32 i = 0; i < parts.size(); ++i)
      parts[i].newMesh->drop();
  }

  bool LMGather(ISceneNode *root, f32 density, LMMode mode, int maxAtlasSize, u32 &atlasSize,
                bool useTextureAlbedo, const char *api,
                core::array<LMNodePart> &parts, core::array<LMTri> &tris,
                core::array<LMChart> &charts, core::array<LMLight> &lights,
                LMBvh &bvh, core::array<LMRef> &pool, f32 &dirMaxDist, f32 &bias)
  {
    char msg[256];
    CollectNodes(root, parts, lights);
    if (parts.empty())
    {
      sprintf(msg, "%s: no static mesh nodes found.", api);
      _Device()->getLogger()->log(msg, ELL_WARNING);
      return false;
    }
    for (u32 i = 0; i < parts.size(); ++i)
      BakeNode(parts[i], density, mode, tris, charts);
    if (tris.empty())
    {
      DropParts(parts);
      sprintf(msg, "%s: no lightmapped geometry found.", api);
      _Device()->getLogger()->log(msg, ELL_WARNING);
      return false;
    }
    aabbox3df sceneBox;
    {
      const LMTri &t0 = tris[0];
      sceneBox = aabbox3df(t0.a, t0.a);
    }
    for (u32 i = 0; i < tris.size(); ++i)
    {
      sceneBox.addInternalPoint(tris[i].a);
      sceneBox.addInternalPoint(tris[i].b);
      sceneBox.addInternalPoint(tris[i].c);
    }
    const f32 extent = sceneBox.getExtent().getLength();
    dirMaxDist = extent * 2.f + 10.f;
    if (mode == LM_VERTEX)
    {
      const f32 vb = extent * 0.001f;
      bias = vb < 0.05f ? 0.05f : vb;
    }
    else
      bias = LM_BIAS_TEXELS / density;
    if (mode == LM_TEXTURE)
    {
      if (!PackCharts(charts, maxAtlasSize, atlasSize))
      {
        DropParts(parts);
        sprintf(msg, "%s: atlas overflow, increase maxAtlasSize or lower texelDensity.", api);
        _Device()->getLogger()->log(msg, ELL_WARNING);
        return false;
      }
    }
    bvh.tris = &tris;
    bvh.order.set_used(tris.size());
    for (u32 i = 0; i < tris.size(); ++i)
      bvh.order[i] = i;
    pool.set_used(tris.size());
    BvhBuildIndex(bvh, pool, 0, (int)tris.size());
    ComputeAlbedos(tris, useTextureAlbedo);
    return true;
  }

  void UpdateTriAverages(core::array<LMTri> &tris, const core::array<LMChart> &charts,
                         LMMode mode, f32 density, core::array<SColorf> &avg)
  {
    if (mode == LM_VERTEX)
    {
      for (u32 ti = 0; ti < tris.size(); ++ti)
        avg[ti] = LMSampleAverage(tris[ti]);
      return;
    }
    for (u32 ti = 0; ti < tris.size(); ++ti)
    {
      const LMTri &tri = tris[ti];
      SColorf sum;
      sum.r = sum.g = sum.b = 0.f;
      u32 count = 0;
      if (tri.chart >= 0)
      {
        const LMChart &chart = charts[(u32)tri.chart];
        const u32 w = (u32)(chart.uMax - chart.uMin + 1);
        for (int ty = chart.vMin; ty <= chart.vMax; ++ty)
        {
          for (int tx = chart.uMin; tx <= chart.uMax; ++tx)
          {
            const u32 si = (u32)((ty - chart.vMin) * (int)w + (tx - chart.uMin));
            if (!chart.covered[si] || !LMTexelCovered(tri, tx, ty, density))
              continue;
            sum.r += chart.samples[si].r;
            sum.g += chart.samples[si].g;
            sum.b += chart.samples[si].b;
            ++count;
          }
        }
        if (count == 0)
        {
          for (u32 si = 0; si < chart.covered.size(); ++si)
          {
            if (!chart.covered[si])
              continue;
            sum.r += chart.samples[si].r;
            sum.g += chart.samples[si].g;
            sum.b += chart.samples[si].b;
            ++count;
          }
        }
      }
      if (count)
      {
        sum.r /= (f32)count;
        sum.g /= (f32)count;
        sum.b /= (f32)count;
      }
      avg[ti] = sum;
    }
  }

  void LMRadiosity(core::array<LMTri> &tris, core::array<LMChart> &charts, LMMode mode, f32 density,
                   const core::array<LMLight> &lights, const LMBvh &bvh,
                   f32 dirMaxDist, f32 bias, int bounces)
  {
    const SColorf ambient = _Device()->getSceneManager()->getAmbientLight();
    core::array<SColorf> avg;
    avg.set_used(tris.size());

    if (mode == LM_TEXTURE)
    {
      for (u32 ci = 0; ci < charts.size(); ++ci)
      {
        LMChart &chart = charts[ci];
        const u32 w = (u32)(chart.uMax - chart.uMin + 1);
        const u32 h = (u32)(chart.vMax - chart.vMin + 1);
        const u32 n = w * h;
        chart.samples.set_used(n);
        chart.covered.set_used(n);
        for (u32 si = 0; si < n; ++si)
          chart.covered[si] = 0;
        for (u32 m = 0; m < chart.triIndices.size(); ++m)
        {
          const u32 triIndex = chart.triIndices[m];
          const LMTri &tri = tris[triIndex];
          for (int ty = chart.vMin; ty <= chart.vMax; ++ty)
          {
            for (int tx = chart.uMin; tx <= chart.uMax; ++tx)
            {
              if (LMTexelCovered(tri, tx, ty, density))
                chart.covered[(u32)((ty - chart.vMin) * (int)w + (tx - chart.uMin))] = 1;
            }
          }
          // Sub-texel triangle: force the texel nearest the centroid so the chart still bakes.
          int axisU, axisV, axisW;
          GetPlaneAxes(chart.plane, axisU, axisV, axisW);
          f32 cu, cv;
          PlaneCoord(tri.centroid, axisU, axisV, cu, cv);
          int ctx = (int)floorf(cu * density);
          int cty = (int)floorf(cv * density);
          if (ctx < chart.uMin) ctx = chart.uMin;
          if (ctx > chart.uMax) ctx = chart.uMax;
          if (cty < chart.vMin) cty = chart.vMin;
          if (cty > chart.vMax) cty = chart.vMax;
          chart.covered[(u32)((cty - chart.vMin) * (int)w + (ctx - chart.uMin))] = 1;
        }
        const u32 selfTri = chart.triIndices.size() > 0 ? chart.triIndices[0] : 0;
        for (u32 si = 0; si < n; ++si)
        {
          if (!chart.covered[si])
            continue;
          const int tx = chart.uMin + (int)(si % w);
          const int ty = chart.vMin + (int)(si / w);
          const vector3df p = TexelPoint(chart.plane, chart.normal, chart.point, tx, ty, density);
          SColorf col = ShadePoint(p, chart.normal, chart.normal, lights, bvh, selfTri, dirMaxDist, bias);
          AddClamp(col, ambient);
          chart.samples[si] = col;
        }
      }
      UpdateTriAverages(tris, charts, mode, density, avg);
      // Progressive radiosity: reflect each surface's radiance onto every other surface.
      for (int pass = 0; pass < bounces; ++pass)
      {
        for (u32 ci = 0; ci < charts.size(); ++ci)
        {
          LMChart &chart = charts[ci];
          const u32 w = (u32)(chart.uMax - chart.uMin + 1);
          const u32 n = chart.samples.size();
          const u32 selfTri = chart.triIndices.size() > 0 ? chart.triIndices[0] : 0;
          for (u32 si = 0; si < n; ++si)
          {
            if (!chart.covered[si])
              continue;
            const int tx = chart.uMin + (int)(si % w);
            const int ty = chart.vMin + (int)(si / w);
            const vector3df p = TexelPoint(chart.plane, chart.normal, chart.point, tx, ty, density);
            AddClamp(chart.samples[si], GatherBounce(p, chart.normal, chart.normal, selfTri, tris, avg, bvh, bias));
          }
        }
        UpdateTriAverages(tris, charts, mode, density, avg);
      }
      return;
    }

    for (u32 ti = 0; ti < tris.size(); ++ti)
    {
      LMTri &tri = tris[ti];
      tri.samples.set_used(LMSampleCount(tri, mode));
      tri.covered.set_used(tri.samples.size());
      const u32 n = tri.samples.size();
      for (u32 si = 0; si < n; ++si)
        tri.covered[si] = 1;
      for (u32 si = 0; si < n; ++si)
      {
        vector3df p, norm;
        LMSamplePos(tri, mode, si, density, p, norm);
        SColorf col = ShadePoint(p, norm, tris[ti].normal, lights, bvh, ti, dirMaxDist, bias);
        AddClamp(col, ambient);
        tri.samples[si] = col;
      }
      avg[ti] = LMSampleAverage(tri);
    }
    // Progressive radiosity: reflect each surface's radiance onto every other surface.
    for (int pass = 0; pass < bounces; ++pass)
    {
      for (u32 ti = 0; ti < tris.size(); ++ti)
      {
        LMTri &tri = tris[ti];
        const u32 n = tri.samples.size();
        for (u32 si = 0; si < n; ++si)
        {
          if (!tri.covered[si])
            continue;
          vector3df p, norm;
          LMSamplePos(tri, mode, si, density, p, norm);
          AddClamp(tri.samples[si], GatherBounce(p, norm, tris[ti].normal, ti, tris, avg, bvh, bias));
        }
        avg[ti] = LMSampleAverage(tri);
      }
    }
  }

} // namespace

extern "C"
{

  EXPORT IImage *CALL BakeLightmap(ISceneNode *root, float texelDensity, int maxAtlasSize,
                                    int bounces, bool useTextureAlbedo)
  {
    if (texelDensity <= 0.f)
      texelDensity = 8.f;
    if (maxAtlasSize <= 0)
      maxAtlasSize = 2048;
    if (bounces < 0)
      bounces = 0;

    core::array<LMNodePart> parts;
    core::array<LMTri> tris;
    core::array<LMChart> charts;
    core::array<LMLight> lights;
    LMBvh bvh;
    core::array<LMRef> pool;
    u32 atlasSize = 0;
    f32 dirMaxDist = 0.f, bias = 0.f;
    if (!LMGather(root, texelDensity, LM_TEXTURE, maxAtlasSize, atlasSize, useTextureAlbedo,
                  "BakeLightmap", parts, tris, charts, lights, bvh, pool, dirMaxDist, bias))
      return NULL;

    LMRadiosity(tris, charts, LM_TEXTURE, texelDensity, lights, bvh, dirMaxDist, bias, bounces);
    LMDilateCharts(charts);
    LMAssignUVs(tris, charts, texelDensity, atlasSize);

    const ECOLOR_FORMAT format =
        _Device()->getVideoDriver()->getTextureCreationFlag(ETCF_ALWAYS_32_BIT)
            ? ECF_A8R8G8B8
            : ECF_A1R5G5B5;
    IImage *pixmap = _Device()->getVideoDriver()->createImage(format, dimension2du(atlasSize, atlasSize));
    if (pixmap)
      pixmap->fill(SColor(0));

    for (u32 ci = 0; ci < charts.size(); ++ci)
    {
      const LMChart &chart = charts[ci];
      const u32 w = (u32)(chart.uMax - chart.uMin + 1);
      for (int ty = chart.vMin; ty <= chart.vMax; ++ty)
      {
        for (int tx = chart.uMin; tx <= chart.uMax; ++tx)
        {
          const SColorf &col = chart.samples[(u32)((ty - chart.vMin) * (int)w + (tx - chart.uMin))];
          pixmap->setPixel(chart.atlasX + (tx - chart.uMin), chart.atlasY + (ty - chart.vMin), LMColor(col));
        }
      }
    }

    static int lmCounter = 0;
    char name[64];
    sprintf(name, "__lightmap_%d", lmCounter++);
    // The atlas must not get a mipmap chain: mip generation averages the whole atlas, so distant
    // surfaces blend unrelated charts together and produce dark bleeding along edges. The renderer
    // switches the min filter per texture (COGLES2Driver checks tmpTexture->hasMipMaps()), so
    // disabling creation for the lightmap alone leaves the diffuse layer's mipmaps untouched.
    IVideoDriver *driver = _Device()->getVideoDriver();
    const bool oldMips = driver->getTextureCreationFlag(video::ETCF_CREATE_MIP_MAPS);
    driver->setTextureCreationFlag(video::ETCF_CREATE_MIP_MAPS, false);
    ITexture *tex = driver->addTexture(name, pixmap);
    driver->setTextureCreationFlag(video::ETCF_CREATE_MIP_MAPS, oldMips);
    if (tex)
    {
      for (u32 i = 0; i < parts.size(); ++i)
      {
        LMNodePart &part = parts[i];
        if (!part.lightmapped)
          continue;
        SMesh *m = part.newMesh;
        for (u32 j = 0; j < m->getMeshBufferCount(); ++j)
        {
          IMeshBuffer *mb = m->getMeshBuffer(j);
          if (mb->getVertexType() == EVT_2TCOORDS)
          {
            SMaterial &mat = mb->getMaterial();
            SetMaterialType(&mat, MATERIAL_LIGHTMAP);
            mat.setFlag(EMF_LIGHTING, true);
            mat.setTexture(1, tex);
            // Clamp instead of repeat so the filter never wraps samples from the atlas border
            // into a neighboring chart; the chart padding is already dilated to match.
            mat.TextureLayer[1].TextureWrapU = video::ETC_CLAMP_TO_EDGE;
            mat.TextureLayer[1].TextureWrapV = video::ETC_CLAMP_TO_EDGE;
            SetMaterialFlag(&mat, FLAG_VERTEXCOLORS, false);
          }
        }
        m->recalculateBoundingBox();
        part.node->setMesh(m, true);
      }
    }
    else
    {
      _Device()->getLogger()->log("BakeLightmap: could not create lightmap texture.", ELL_WARNING);
    }
    DropParts(parts);
    return pixmap;
  }

  EXPORT void CALL BakeVertexLightmap(ISceneNode *root, int bounces, bool useTextureAlbedo)
  {
    if (bounces < 0)
      bounces = 0;

    core::array<LMNodePart> parts;
    core::array<LMTri> tris;
    core::array<LMChart> charts;
    core::array<LMLight> lights;
    LMBvh bvh;
    core::array<LMRef> pool;
    u32 atlasSize = 0;
    f32 dirMaxDist = 0.f, bias = 0.f;
    if (!LMGather(root, 1.f, LM_VERTEX, 0, atlasSize, useTextureAlbedo,
                  "BakeVertexLightmap", parts, tris, charts, lights, bvh, pool, dirMaxDist, bias))
      return;

    LMRadiosity(tris, charts, LM_VERTEX, 1.f, lights, bvh, dirMaxDist, bias, bounces);

    for (u32 ti = 0; ti < tris.size(); ++ti)
    {
      const LMTri &tri = tris[ti];
      for (int k = 0; k < 3; ++k)
      {
        const SColorf &c = tri.samples[(u32)k];
        S3DVertex2TCoords &vv = tri.dst->Vertices[tri.firstVertex + k];
        vv.Color = LMColor(c);
      }
    }

    for (u32 i = 0; i < parts.size(); ++i)
    {
      LMNodePart &part = parts[i];
      if (!part.lightmapped)
        continue;
      SMesh *m = part.newMesh;
      for (u32 j = 0; j < m->getMeshBufferCount(); ++j)
      {
        IMeshBuffer *mb = m->getMeshBuffer(j);
        if (mb->getVertexType() == EVT_2TCOORDS)
        {
          SMaterial &mat = mb->getMaterial();
          SetMaterialType(&mat, MATERIAL_SOLID);
          mat.setFlag(EMF_LIGHTING, false);
          SetMaterialFlag(&mat, FLAG_VERTEXCOLORS, true);
        }
      }
      m->recalculateBoundingBox();
      part.node->setMesh(m, true);
    }
    DropParts(parts);
  }

} // extern "C"