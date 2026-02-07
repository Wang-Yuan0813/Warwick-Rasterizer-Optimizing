#include <iostream>
#define _USE_MATH_DEFINES
#include <cmath>

#include "GamesEngineeringBase.h" // Include the GamesEngineeringBase header
#include <algorithm>
#include <chrono>

#include <cmath>
#include "matrix.h"
#include "colour.h"
#include "mesh.h"
#include "zbuffer.h"
#include "renderer.h"
#include "RNG.h"
#include "light.h"
#include "triangle.h"
#include "threadpool.h"

ThreadPool threadPool(11); // Global thread pool for parallel processing

class TrianglesCollector {
public:
    std::mutex mtx;
    std::vector<triangle> triangles;
    void addTriangle(const triangle& tri) {
        std::lock_guard<std::mutex> lock(mtx);
        triangles.push_back(tri);
	}
};

// Main rendering function that processes a mesh, transforms its vertices, applies lighting, and draws triangles on the canvas.
// Input Variables:
// - renderer: The Renderer object used for drawing.
// - mesh: Pointer to the Mesh object containing vertices and triangles to render.
// - camera: Matrix representing the camera's transformation.
// - L: Light object representing the lighting parameters.

#if 0

void iterateMT(Renderer& renderer, Mesh* mesh, matrix& camera, Light& L, const matrix& p, unsigned int start, unsigned int end) {

    for (unsigned int i = start; i < end; i++) {
        triIndices& ind = mesh->triangles[i];
        Vertex t[3]; // Temporary array to store transformed triangle vertices

        // Transform each vertex of the triangle
        for (unsigned int j = 0; j < 3; j++) {
            t[j].p = p * mesh->vertices[ind.v[j]].p; // Apply transformations
            t[j].p.divideW(); // Perspective division to normalize coordinates

            // Transform normals into world space for accurate lighting
            // no need for perspective correction as no shearing or non-uniform scaling
            t[j].normal = mesh->world * mesh->vertices[ind.v[j]].normal;
            t[j].normal.normalise();

            // Map normalized device coordinates to screen space
            t[j].p[0] = (t[j].p[0] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getWidth());
            t[j].p[1] = (t[j].p[1] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getHeight());
            t[j].p[1] = renderer.canvas.getHeight() - t[j].p[1]; // Invert y-axis

            // Copy vertex colours
            t[j].rgb = mesh->vertices[ind.v[j]].rgb;
        }

        // Clip triangles with Z-values outside [-1, 1]
        if (fabs(t[0].p[2]) > 1.0f || fabs(t[1].p[2]) > 1.0f || fabs(t[2].p[2]) > 1.0f) continue;

        // Create a triangle object and render it
        
        triangle tri(t[0], t[1], t[2]);
        //triangles.addTriangle(tri);
        tri.draw(renderer, L, mesh->ka, mesh->kd);
    }
}


void buildScreenTris(Renderer& renderer, Mesh* mesh, const matrix& camera, std::vector<ScreenTriangle>& out){
    matrix p = renderer.perspective * camera * mesh->world;
    const int W = renderer.canvas.getWidth();
    const int H = renderer.canvas.getHeight();

    out.clear();
    out.reserve(mesh->triangles.size());

    for (unsigned i = 0; i < mesh->triangles.size(); ++i) {
        triIndices& ind = mesh->triangles[i];

        Vertex t[3];
        for (int j = 0; j < 3; ++j) {
            t[j].p = p * mesh->vertices[ind.v[j]].p;
            t[j].p.divideW();

            t[j].normal = mesh->world * mesh->vertices[ind.v[j]].normal;
            t[j].normal.normalise();

            t[j].p[0] = (t[j].p[0] + 1.f) * 0.5f * W;
            t[j].p[1] = (t[j].p[1] + 1.f) * 0.5f * H;
            t[j].p[1] = H - t[j].p[1];

            t[j].rgb = mesh->vertices[ind.v[j]].rgb;
        }

        if (fabs(t[0].p[2]) > 1.0f || fabs(t[1].p[2]) > 1.0f || fabs(t[2].p[2]) > 1.0f)
            continue;

        ScreenTriangle st(t[0], t[1], t[2], renderer);
        out.push_back(std::move(st));
    }
}


constexpr int TILE = 16;

void binTriangles(const std::vector<ScreenTriangle>& tris, int width, int height, std::vector<std::vector<int>>& bins, int& tilesX, int& tilesY){
    tilesX = (width + TILE - 1) / TILE;
    tilesY = (height + TILE - 1) / TILE;
    bins.assign(tilesX * tilesY, {});

    for (int i = 0; i < (int)tris.size(); ++i) {
        const auto& t = tris[i];

        int tx0 = t.minV.x / TILE;
        int tx1 = t.maxV.x / TILE;
        int ty0 = t.minV.y / TILE;
        int ty1 = t.maxV.y / TILE;

        for (int ty = ty0; ty <= ty1; ++ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                bins[ty * tilesX + tx].push_back(i);
            }
        }
    }
}


void rasterTilesParallel(Renderer& renderer, Light& L, Mesh* mesh, std::vector<ScreenTriangle>& tris, const std::vector<std::vector<int>>& bins, int tilesX, int tilesY){
    
    const int W = renderer.canvas.getWidth();
    const int H = renderer.canvas.getHeight();

    int tileCount = tilesX * tilesY;

    int workers = (int)threadPool.size();
    int tilesPerTask = std::max(1, tileCount / (workers*8));

    for (int t0 = 0; t0 < tileCount; t0 += tilesPerTask) {
        int t1 = std::min(tileCount, t0 + tilesPerTask);

        threadPool.submit([ &, t0, t1]{
            for (int tid = t0; tid < t1; ++tid) {
                int tx = tid % tilesX;
                int ty = tid / tilesX;

                int x0 = tx * TILE;
                int y0 = ty * TILE;
                int x1 = std::min(W, x0 + TILE);
                int y1 = std::min(H, y0 + TILE);

                const auto& list = bins[tid];
                for (int triIdx : list) {
                    auto& tri = tris[triIdx];

                    int rx0 = std::max(x0, (int)tri.minV.x);
                    int ry0 = std::max(y0, (int)tri.minV.y);
                    int rx1 = std::min(x1, (int)tri.maxV.x + 1);
                    int ry1 = std::min(y1, (int)tri.maxV.y + 1);

                    if (rx0 < rx1 && ry0 < ry1) {
                        tri.rasterTriInRect(renderer, L, mesh->ka, mesh->kd, rx0, ry0, rx1, ry1);
                    }
                }
            }
            });
    }
    threadPool.waitForTasks();
}


void render(Renderer& renderer, Mesh* mesh, matrix& camera, Light& L) {

    /*std::vector<ScreenTriangle> tris;
    buildScreenTris(renderer, mesh, camera, tris);

    std::vector<std::vector<int>> bins;
    int tilesX, tilesY;
    binTriangles(tris, renderer.canvas.getWidth(), renderer.canvas.getHeight(), bins, tilesX, tilesY);

    rasterTilesParallel(renderer, L, mesh, tris, bins, tilesX, tilesY);*/

    //the fastest method so far ---------------------------
    matrix p = renderer.perspective * camera * mesh->world;

    const unsigned int triCount = mesh->triangles.size();
    const unsigned int procNum = threadPool.size();

    const unsigned int chunks = procNum * 4;
    const unsigned int trisPerChunk = (triCount + chunks - 1) / chunks;

    TrianglesCollector triangles;

    for (unsigned int i = 0; i < chunks; ++i) {
        unsigned int start = i * trisPerChunk;
        if (start >= triCount) break;
        unsigned int end = triCount < start + trisPerChunk ? triCount : start + trisPerChunk;
        Mesh* meshPtr = mesh;
        threadPool.submit([&, start, end, meshPtr]() {
            iterateMT(renderer, meshPtr, camera, L, p, start, end);
            });
    }
    threadPool.waitForTasks();

    /*
    // Combine perspective, camera, and world transformations for the mesh
    matrix p = renderer.perspective * camera * mesh->world;
	std::vector<triangle> trianglesToDraw;

    // Iterate through all triangles in the mesh
    for (triIndices& ind : mesh->triangles) {
        Vertex t[3]; // Temporary array to store transformed triangle vertices

        // Transform each vertex of the triangle
        for (unsigned int i = 0; i < 3; i++) {
            t[i].p = p * mesh->vertices[ind.v[i]].p; // Apply transformations
            t[i].p.divideW(); // Perspective division to normalize coordinates

            // Transform normals into world space for accurate lighting
            // no need for perspective correction as no shearing or non-uniform scaling
            t[i].normal = mesh->world * mesh->vertices[ind.v[i]].normal;
            t[i].normal.normalise();

            // Map normalized device coordinates to screen space
            t[i].p[0] = (t[i].p[0] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getWidth());
            t[i].p[1] = (t[i].p[1] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getHeight());
            t[i].p[1] = renderer.canvas.getHeight() - t[i].p[1]; // Invert y-axis

            // Copy vertex colours
            t[i].rgb = mesh->vertices[ind.v[i]].rgb;
        }

        // Clip triangles with Z-values outside [-1, 1]
        if (fabs(t[0].p[2]) > 1.0f || fabs(t[1].p[2]) > 1.0f || fabs(t[2].p[2]) > 1.0f) continue;

        // Create a triangle object and render it
        triangle tri(t[0], t[1], t[2]);
		trianglesToDraw.emplace_back(tri);
        //tri.draw(renderer, L, mesh->ka, mesh->kd);
    }
    
    const unsigned int procNum = threadPool.size();

    const unsigned int chunks = procNum * 4;
    const unsigned int trisPerChunk = (trianglesToDraw.size() + chunks - 1) / chunks;

    for (unsigned int i = 0; i < chunks; ++i) {
        unsigned int start = i * trisPerChunk;
        if (start >= trianglesToDraw.size()) break;
        unsigned int end = trianglesToDraw.size() < start + trisPerChunk ? trianglesToDraw.size() : start + trisPerChunk;
        threadPool.submit([=, &renderer, &L, &mesh, &trianglesToDraw]() {
            for (unsigned int j = start; j < end; j++) {
                trianglesToDraw[j].draw(renderer, L, mesh->ka, mesh->kd);
            }
            });
	}
	threadPool.waitForTasks();*/

    
    
    /*for (auto& tri : triangles.triangles) {
		tri.draw(renderer, L, mesh->ka, mesh->kd);
	}*/

    /*matrix p = renderer.perspective * camera * mesh->world;
	unsigned int triCount = mesh->triangles.size();
	const unsigned int procNum = 4;
	unsigned int trisPerThread = triCount / procNum;
	std::vector<std::thread> threads(procNum);
    for(int i = 0; i < procNum; i++) {
        unsigned int start = i * trisPerThread;
        unsigned int end = (i == procNum - 1) ? triCount : start + trisPerThread; // last thread may take extra tris
        threads[i] = std::thread(iterateMT, std::ref(renderer), mesh, std::ref(camera), std::ref(L), std::ref(p), start, end);
	}

    for (auto& thread : threads) {
        thread.join();
    }*/
}
#else
void render(Renderer& renderer, Mesh* mesh, matrix& camera, Light& L) {
    // Combine perspective, camera, and world transformations for the mesh
    matrix p = renderer.perspective * camera * mesh->world;

    // Iterate through all triangles in the mesh
    for (triIndices& ind : mesh->triangles) {
        Vertex t[3]; // Temporary array to store transformed triangle vertices

        // Transform each vertex of the triangle
        for (unsigned int i = 0; i < 3; i++) {
            t[i].p = p * mesh->vertices[ind.v[i]].p; // Apply transformations
            t[i].p.divideW(); // Perspective division to normalize coordinates

            // Transform normals into world space for accurate lighting
            // no need for perspective correction as no shearing or non-uniform scaling
            t[i].normal = mesh->world * mesh->vertices[ind.v[i]].normal;
            t[i].normal.normalise();

            // Map normalized device coordinates to screen space
            t[i].p[0] = (t[i].p[0] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getWidth());
            t[i].p[1] = (t[i].p[1] + 1.f) * 0.5f * static_cast<float>(renderer.canvas.getHeight());
            t[i].p[1] = renderer.canvas.getHeight() - t[i].p[1]; // Invert y-axis

            // Copy vertex colours
            t[i].rgb = mesh->vertices[ind.v[i]].rgb;
        }

        // Clip triangles with Z-values outside [-1, 1]
        if (fabs(t[0].p[2]) > 1.0f || fabs(t[1].p[2]) > 1.0f || fabs(t[2].p[2]) > 1.0f) continue;

        // Create a triangle object and render it
        triangle tri(t[0], t[1], t[2]);
        tri.draw(renderer, L, mesh->ka, mesh->kd);
    }
}
#endif


// Test scene function to demonstrate rendering with user-controlled transformations
// No input variables
#if 0
void sceneTest() {
    Renderer renderer;
    // create light source {direction, diffuse intensity, ambient intensity}
    Light L{ vec4(0.f, 1.f, 1.f, 0.f), colour(1.0f, 1.0f, 1.0f), colour(0.2f, 0.2f, 0.2f) };
    // camera is just a matrix
    matrix camera = matrix::makeIdentity(); // Initialize the camera with identity matrix

    bool running = true; // Main loop control variable

    std::vector<Mesh*> scene; // Vector to store scene objects

    // Create a sphere and a rectangle mesh
    Mesh mesh = Mesh::makeSphere(1.0f, 10, 20);
    //Mesh mesh2 = Mesh::makeRectangle(-2, -1, 2, 1);

    // add meshes to scene
    scene.push_back(&mesh);
   // scene.push_back(&mesh2); 

    float x = 0.0f, y = 0.0f, z = -4.0f; // Initial translation parameters
    mesh.world = matrix::makeTranslation(x, y, z);
    //mesh2.world = matrix::makeTranslation(x, y, z) * matrix::makeRotateX(0.01f);

    // Main rendering loop
    while (running) {
        renderer.canvas.checkInput(); // Handle user input
        renderer.clear(); // Clear the canvas for the next frame

        // Apply transformations to the meshes
     //   mesh2.world = matrix::makeTranslation(x, y, z) * matrix::makeRotateX(0.01f);
        mesh.world = matrix::makeTranslation(x, y, z);

        // Handle user inputs for transformations
        if (renderer.canvas.keyPressed(VK_ESCAPE)) break;
        if (renderer.canvas.keyPressed('A')) x += -0.1f;
        if (renderer.canvas.keyPressed('D')) x += 0.1f;
        if (renderer.canvas.keyPressed('W')) y += 0.1f;
        if (renderer.canvas.keyPressed('S')) y += -0.1f;
        if (renderer.canvas.keyPressed('Q')) z += 0.1f;
        if (renderer.canvas.keyPressed('E')) z += -0.1f;

        // Render each object in the scene
        for (auto& m : scene)
            render(renderer, m, camera, L);

        renderer.present(); // Display the rendered frame
    }
}
#endif
// Utility function to generate a random rotation matrix
// No input variables
matrix makeRandomRotation() {
    RandomNumberGenerator& rng = RandomNumberGenerator::getInstance();
    unsigned int r = rng.getRandomInt(0, 3);

    switch (r) {
    case 0: return matrix::makeRotateX(rng.getRandomFloat(0.f, 2.0f * M_PI));
    case 1: return matrix::makeRotateY(rng.getRandomFloat(0.f, 2.0f * M_PI));
    case 2: return matrix::makeRotateZ(rng.getRandomFloat(0.f, 2.0f * M_PI));
    default: return matrix::makeIdentity();
    }
}

// Function to render a scene with multiple objects and dynamic transformations
// No input variables
#if 1
void scene1() {
    Renderer renderer;
    matrix camera;
    Light L{ vec4(0.f, 1.f, 1.f, 0.f), colour(1.0f, 1.0f, 1.0f), colour(0.2f, 0.2f, 0.2f) };

    bool running = true;

    std::vector<Mesh*> scene;

    // Create a scene of 40 cubes with random rotations
    for (unsigned int i = 0; i < 20; i++) {
        Mesh* m = new Mesh();
        *m = Mesh::makeCube(1.f);
        m->world = matrix::makeTranslation(-2.0f, 0.0f, (-3 * static_cast<float>(i))) * makeRandomRotation();
        scene.push_back(m);
        m = new Mesh();
        *m = Mesh::makeCube(1.f);
        m->world = matrix::makeTranslation(2.0f, 0.0f, (-3 * static_cast<float>(i))) * makeRandomRotation();
        scene.push_back(m);
    }

    float zoffset = 8.0f; // Initial camera Z-offset
    float step = -0.1f;  // Step size for camera movement

    auto start = std::chrono::high_resolution_clock::now();
    std::chrono::time_point<std::chrono::high_resolution_clock> end;
    int cycle = 0;

    // Main rendering loop
    while (running) {
        renderer.canvas.checkInput();
        renderer.clear();

        camera = matrix::makeTranslation(0, 0, -zoffset); // Update camera position

        // Rotate the first two cubes in the scene
        scene[0]->world = scene[0]->world * matrix::makeRotateXYZ(0.1f, 0.1f, 0.0f);
        scene[1]->world = scene[1]->world * matrix::makeRotateXYZ(0.0f, 0.1f, 0.2f);

        if (renderer.canvas.keyPressed(VK_ESCAPE)) break;

        zoffset += step;
        if (zoffset < -60.f || zoffset > 8.f) {
            step *= -1.f;
            if (++cycle % 2 == 0) {
                end = std::chrono::high_resolution_clock::now();
                std::cout << cycle / 2 << " :" << std::chrono::duration<double, std::milli>(end - start).count() << "ms\n";
                start = std::chrono::high_resolution_clock::now();
            }
        }

#if 0
        for (auto& m : scene)
            render(renderer, m, camera, L);
#else
        const unsigned int mCount = scene.size();
        const unsigned int procNum = threadPool.size();
        const unsigned int chunks = procNum * 1;
        const unsigned int mPerChunk = (mCount + chunks - 1) / chunks;

        for (unsigned int i = 0; i < chunks; ++i) {
            unsigned int start = i * mPerChunk;
            if (start >= mCount) break;
            unsigned int end = mCount < start + mPerChunk ? mCount : start + mPerChunk;

            threadPool.submit([start, end, &renderer, &scene, &camera, &L] {
                for (size_t i = start; i < end; ++i) {
                    render(renderer, scene[i], camera, L);
                }
                });
        }
        threadPool.waitForTasks();
#endif

        renderer.present();
    }

    for (auto& m : scene)
        delete m;
}
#endif
// Scene with a grid of cubes and a moving sphere
// No input variables
void scene2() {
    Renderer renderer;
    matrix camera = matrix::makeIdentity();
    Light L{ vec4(0.f, 1.f, 1.f, 0.f), colour(1.0f, 1.0f, 1.0f), colour(0.2f, 0.2f, 0.2f) };

    std::vector<Mesh*> scene;

    struct rRot { float x; float y; float z; }; // Structure to store random rotation parameters
    std::vector<rRot> rotations;

    RandomNumberGenerator& rng = RandomNumberGenerator::getInstance();

    // Create a grid of cubes with random rotations
    for (unsigned int y = 0; y < 6; y++) {
        for (unsigned int x = 0; x < 8; x++) {
            Mesh* m = new Mesh();
            *m = Mesh::makeCube(1.f);
            scene.push_back(m);
            m->world = matrix::makeTranslation(-7.0f + (static_cast<float>(x) * 2.f), 5.0f - (static_cast<float>(y) * 2.f), -8.f);
            rRot r{ rng.getRandomFloat(-.1f, .1f), rng.getRandomFloat(-.1f, .1f), rng.getRandomFloat(-.1f, .1f) };
            rotations.push_back(r);
        }
    }

    // Create a sphere and add it to the scene
    Mesh* sphere = new Mesh();
    *sphere = Mesh::makeSphere(1.0f, 10, 20);
    scene.push_back(sphere);
    float sphereOffset = -6.f;
    float sphereStep = 0.1f;
    sphere->world = matrix::makeTranslation(sphereOffset, 0.f, -6.f);

    auto start = std::chrono::high_resolution_clock::now();
    std::chrono::time_point<std::chrono::high_resolution_clock> end;
    int cycle = 0;


    bool running = true;
    while (running) {
        renderer.canvas.checkInput();
        renderer.clear();

        // Rotate each cube in the grid
        for (unsigned int i = 0; i < rotations.size(); i++)
            scene[i]->world = scene[i]->world * matrix::makeRotateXYZ(rotations[i].x, rotations[i].y, rotations[i].z);

        // Move the sphere back and forth
        sphereOffset += sphereStep;
        sphere->world = matrix::makeTranslation(sphereOffset, 0.f, -6.f);
        if (sphereOffset > 6.0f || sphereOffset < -6.0f) {
            sphereStep *= -1.f;
            if (++cycle % 2 == 0) {
                end = std::chrono::high_resolution_clock::now();
                std::cout << cycle / 2 << " :" << std::chrono::duration<double, std::milli>(end - start).count() << "ms\n";
                start = std::chrono::high_resolution_clock::now();
            }
        }

        if (renderer.canvas.keyPressed(VK_ESCAPE)) break;
#if 0
        for (auto& m : scene)
            render(renderer, m, camera, L);
#else
        const unsigned int mCount = scene.size();
        const unsigned int procNum = threadPool.size();
        const unsigned int chunks = procNum * 1;
        const unsigned int mPerChunk = (mCount + chunks - 1) / chunks;

        //TrianglesCollector triangles;

        for (unsigned int i = 0; i < chunks; ++i) {
            unsigned int start = i * mPerChunk;
            if (start >= mCount) break;
            unsigned int end = mCount < start + mPerChunk ? mCount : start + mPerChunk;

            threadPool.submit([start, end, &renderer, &scene, &camera, &L]{
                for (size_t i = start; i < end; ++i) {
                    render(renderer, scene[i], camera, L);
                }
                });
        }
        threadPool.waitForTasks();
#endif

        renderer.present();
    }

    for (auto& m : scene)
        delete m;
}

void scene3() {
    Renderer renderer;
    matrix camera = matrix::makeIdentity();
    Light L{ vec4(0.f, 1.f, 1.f, 0.f), colour(1.0f, 1.0f, 1.0f), colour(0.2f, 0.2f, 0.2f) };

    bool running = true;

    const size_t N = 100;   
    const float radius = 30.0f;
    const float cubeSize = 1.0f;  
    const float waveAmp = 7.5f;  
    const float waveSpeed = 0.5f;  
    const float yawSpeed = 0.00f;  
    const float camDist = 40.0f; 

    std::vector<Mesh*> scene;
    scene.reserve(N);

    struct CubeParam {
        float baseAngle;          
        float spinSpeedX, spinSpeedY, spinSpeedZ;
        float spinX = 0.f, spinY = 0.f, spinZ = 0.f;
    };
    std::vector<CubeParam> params;
    params.reserve(N);

    for (size_t i = 0; i < N; ++i) {
        float a = (2.0f * 3.14) * (static_cast<float>(i) / static_cast<float>(N));

        Mesh* m = new Mesh();
        *m = Mesh::makeCube(cubeSize);
        float x = radius * std::cos(a);
        float z = radius * std::sin(a);
        m->world = matrix::makeTranslation(x, 0.f, z);
        scene.push_back(m);

        CubeParam cp;
        cp.baseAngle = a;
        cp.spinSpeedX = 0.015f * (1.f + (i % 3) * 0.2f);
        cp.spinSpeedY = 0.030f * (1.f + (i % 5) * 0.15f);
        cp.spinSpeedZ = 0.010f * (1.f + (i % 7) * 0.1f);
        params.push_back(cp);
    }

    float timePhase = 0.f;
    float ringYaw = 0.f; 

    auto start = std::chrono::high_resolution_clock::now();
    std::chrono::time_point<std::chrono::high_resolution_clock> end;
    int cycle = 0;

    while (running) {
        renderer.canvas.checkInput();
        renderer.clear();

        camera = matrix::makeTranslation(0.f, 0.f, -camDist);

        if (renderer.canvas.keyPressed(VK_ESCAPE)) break;

        timePhase += 0.06f; 
        ringYaw += yawSpeed;

        for (size_t i = 0; i < N; ++i) {
            const float a = params[i].baseAngle;

            const float y = waveAmp * std::sin(a + waveSpeed * timePhase);

            const matrix ringRot = matrix::makeRotateXYZ(0.f, ringYaw, 0.f);
            const float x = radius * std::cos(a);
            const float z = radius * std::sin(a);
            const matrix baseT = matrix::makeTranslation(x, y, z);

            params[i].spinX += params[i].spinSpeedX;
            params[i].spinY += params[i].spinSpeedY;
            params[i].spinZ += params[i].spinSpeedZ;

            const matrix selfR = matrix::makeRotateXYZ(params[i].spinX, params[i].spinY, params[i].spinZ);

            scene[i]->world = ringRot * baseT * selfR;
        }
#if 0
        for (auto& m : scene)
            render(renderer, m, camera, L);
#else
        const size_t mCount = scene.size();
        const size_t procNum = std::max<size_t>(threadPool.size(), 1);
        size_t chunks = std::max<size_t>(1, std::min(procNum * 1, mCount));
        const size_t mPerChunk = (mCount + chunks - 1) / chunks;

        for (size_t ci = 0; ci < chunks; ++ci) {
            const size_t startIdx = ci * mPerChunk;
            if (startIdx >= mCount) break;
            const size_t endIdx = std::min(startIdx + mPerChunk, mCount);

            threadPool.submit([startIdx, endIdx, &renderer, &scene, &camera, &L] {
                for (size_t k = startIdx; k < endIdx; ++k) {
                    render(renderer, scene[k], camera, L);
                }
                });
        }
        threadPool.waitForTasks();
#endif
        if (++cycle % 120 == 0) {
            end = std::chrono::high_resolution_clock::now();
            std::cout << "scene3: "
                << std::chrono::duration<double, std::milli>(end - start).count()
                << " ms\n";
            start = std::chrono::high_resolution_clock::now();
        }

        renderer.present();
    }

    for (auto& m : scene) delete m;
}
// Entry point of the application
// No input variables
int main() {
	//ThreadPool threadPool(4);
    // Uncomment the desired scene function to run
    //scene1();
    
    //scene2();

    scene3();
    //sceneTest(); 
    

    return 0;
}