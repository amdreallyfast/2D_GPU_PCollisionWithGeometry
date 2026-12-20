// the OpenGL version include also includes all previous versions
// Build note: Due to a minefield of preprocessor build flags, the gl_load.hpp must come after 
// the version include.
// Build note: Do NOT mistakenly include _int_gl_4_4.h.  That one doesn't define OpenGL stuff 
// first.
// Build note: Also need to link opengl32.lib (unknown directory, but VS seems to know where it 
// is, so don't put in an "Additional Library Directories" entry for it).
// Build note: Also need to link glload/lib/glloadD.lib.
#include "Include/OpenGlHeaders.h"
#ifdef _WIN32
#include "ThirdParty/glload/include/glload/gl_load.hpp"
#endif

// Build note: Must be included after OpenGL code (in this case, glload).
// Build note: Also need to link freeglut/lib/freeglutD.lib.  However, the linker will try to 
// find "freeglut.lib" (note the lack of "D") instead unless the following preprocessor 
// directives are set either here or in the source-building command line (VS has a
// "Preprocessor" section under "C/C++" for preprocessor definitions).
// Build note: Also need to link winmm.lib (VS seems to know where it is, so don't put in an 
// "Additional Library Directories" entry).
#ifdef _WIN32
#define FREEGLUT_STATIC
#define _LIB
#define FREEGLUT_LIB_PRAGMAS 0
#include "ThirdParty/freeglut/include/GL/freeglut.h"
#else
#include <GL/freeglut.h>    // system package (freeglut3-dev)
#endif

// this linking approach is very useful for portable, crude, barebones demo code, but it is 
// better to link through the project building properties
// (Visual Studio only; the CMake build links these from CMakeLists.txt instead)
#ifdef _MSC_VER
#pragma comment(lib, "ThirdParty/glload/lib/glloadD.lib")
#pragma comment(lib, "opengl32.lib")            // needed for glload::LoadFunctions()
#pragma comment(lib, "ThirdParty/freeglut/lib/freeglutD.lib")
#ifdef WIN32
#pragma comment(lib, "winmm.lib")               // Windows-specific; freeglut needs it
#endif

// apparently the FreeType lib also needs a companion file, "freetype261d.pdb"
#pragma comment (lib, "ThirdParty/freetype-2.6.1/objs/vc2010/Win32/freetype261d.lib")
#endif

#include <stdio.h>
#include <stdlib.h>     // for strtoul
#include <memory>
#include <string>
#include <vector>
#include <algorithm>    // for generating demo data
#include <atomic>       // for the watchdog
#include <chrono>
#include <cstdlib>      // for std::_Exit
#include <thread>

// for basic OpenGL stuff
#include "Include/OpenGlErrorHandling.h"
#include "Shaders/ShaderStorage.h"

// for particles, where they live, and how to update them
#include "ThirdParty/glm/vec2.hpp"
#include "ThirdParty/glm/gtc/matrix_transform.hpp"

#include "Include/Buffers/Particle.h"
#include "Include/Buffers/SSBOs/ParticleSsbo.h"
#include "Include/Buffers/SSBOs/ParticleParticleCollisions/ParticlePropertiesSsbo.h"
#include "Include/Buffers/PersistentAtomicCounterBuffer.h"
#include "Include/ShaderControllers/ParticleReset.h"
#include "Include/ShaderControllers/ParticleUpdate.h"
#include "Include/ShaderControllers/ParticleParticleCollisions.h"
#include "Include/ShaderControllers/RenderParticles.h"
#include "Include/ShaderControllers/RenderGeometry.h"
#include "Include/ShaderControllers/ParticlePolygonCollisions.h"

// for the frame rate counter (and other profiling)
#include "Include/ShaderControllers/ProfilingWaitToFinish.h"
#include "Include/RenderFrameRate/FreeTypeEncapsulated.h"
#include "Include/RenderFrameRate/Stopwatch.h"

Stopwatch gTimer;
FreeTypeEncapsulated gTextAtlases;

ParticleSsbo::SharedPtr particleBuffer = nullptr;
ParticlePropertiesSsbo::SharedPtr particlePropertiesBuffer = nullptr;
std::shared_ptr<ShaderControllers::ParticleReset> particleResetter = nullptr;
std::shared_ptr<ShaderControllers::ParticleUpdate> particleUpdater = nullptr;
std::shared_ptr<ShaderControllers::ParticleParticleCollisions> particleCollisions = nullptr;
std::shared_ptr<ShaderControllers::RenderParticles> particleRenderer = nullptr;
std::shared_ptr<ShaderControllers::RenderGeometry> geometryRenderer = nullptr;
std::shared_ptr<ShaderControllers::ParticlePolygonCollisions> particleGeometryCollisions = nullptr;

const unsigned int MAX_PARTICLE_COUNT = 10000;

// Optional test mode, set from the command line (see main(...)):
//  --frames N          quit after N frames (0, the default, runs until the window closes)
//  --screenshot FILE   with --frames, save the last frame as a binary PPM image before quitting
unsigned int gMaxFrames = 0;
unsigned int gFrameCount = 0;
std::string gScreenshotPath;

// Kill switches, also set from the command line:
//  --watchdog N        if no frame finishes for N seconds (default 10), the program kills itself; 
//                      0 turns this off
//  --seconds N         quit normally after N seconds (0, the default, means no limit)
// Note: A stuck GPU dispatch blocks the main thread inside the driver, so the main thread can't 
// notice its own hang.  The watchdog is a separate CPU thread that watches the frame counter 
// and ends the process from the outside.  Ending the process makes the driver throw away its 
// GPU work, which is the best a program can do; whether the screen comes back depends on the 
// driver.  The iteration caps in the BVH shaders are what keep a bad tree from hanging the GPU in 
// the first place.
unsigned int gWatchdogSeconds = 10;
bool gCheckSort = false;    // --check-sort: verify the GPU radix sort once a second
unsigned int gMaxSeconds = 0;
std::atomic<long long> gLastProgressMs(0);
std::chrono::steady_clock::time_point gProgramStart = std::chrono::steady_clock::now();

/*------------------------------------------------------------------------------------------------
Description:
    Milliseconds since the program started, on a clock that never jumps.
Parameters: None
Returns:    See Description.
Creator:    Claude (12-20-2026)
------------------------------------------------------------------------------------------------*/
long long MillisecondsSinceStart()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now() - gProgramStart).count();
}

/*------------------------------------------------------------------------------------------------
Description:
    Tells the watchdog that the program is still making progress.  Called after every frame and 
    around slow startup steps.
Parameters: None
Returns:    None
Creator:    Claude (12-20-2026)
------------------------------------------------------------------------------------------------*/
void ReportProgress()
{
    gLastProgressMs = MillisecondsSinceStart();
}

/*------------------------------------------------------------------------------------------------
Description:
    Runs on its own thread.  If no progress has been reported for gWatchdogSeconds, prints a 
    message and ends the process immediately (no cleanup, because the main thread is stuck in 
    the driver and normal shutdown would wait on it forever).
Parameters: None
Returns:    None
Creator:    Claude (12-20-2026)
------------------------------------------------------------------------------------------------*/
void WatchdogThread()
{
    const long long limitMs = static_cast<long long>(gWatchdogSeconds) * 1000;
    while (true)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        long long stalledMs = MillisecondsSinceStart() - gLastProgressMs;
        if (stalledMs > limitMs)
        {
            fprintf(stderr, "\nWATCHDOG: no frame finished in %u seconds (last frame: %u).  "
                "The GPU is probably stuck.  Killing the program.\n", gWatchdogSeconds, gFrameCount);
            fflush(stderr);
            std::_Exit(3);
        }
    }
}

/*------------------------------------------------------------------------------------------------
Description:
    Reads the current back buffer and writes it to a binary PPM file (viewable in most image
    viewers, and convertible with "convert out.ppm out.png").  Used by the test mode.
Parameters:
    filePath    Where to write the image.
Returns:    None
Creator:    Claude (12-19-2026)
------------------------------------------------------------------------------------------------*/
void SaveScreenshotPpm(const std::string &filePath)
{
    int width = glutGet(GLUT_WINDOW_WIDTH);
    int height = glutGet(GLUT_WINDOW_HEIGHT);
    std::vector<unsigned char> pixels(width * height * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    FILE *file = fopen(filePath.c_str(), "wb");
    if (file == nullptr)
    {
        fprintf(stderr, "Could not open '%s' for the screenshot\n", filePath.c_str());
        return;
    }
    fprintf(file, "P6\n%d %d\n255\n", width, height);
    for (int row = height - 1; row >= 0; row--)
    {
        // OpenGL's origin is the bottom left, but PPM starts at the top left
        fwrite(&pixels[row * width * 3], 1, width * 3, file);
    }
    fclose(file);
    printf("Saved screenshot to '%s'\n", filePath.c_str());
}


/*------------------------------------------------------------------------------------------------
Description:
    Generates and assigns the particle emitters that will be used by the ParticleReset compute 
    controller.  This function was created to clean up Init().

    Note: I considered taking an argument to the ParticleReset compute controller, but I decided 
    that, since the controller is already a global, I'll just use that.
Parameters: None
Returns:    None
Creator:    John Cox, 6/2017
------------------------------------------------------------------------------------------------*/
void GenerateParticleEmitters()
{
    // used in the capricioius event that I want to rotate everything.  
    //glm::mat4 windowSpaceTransform = glm::rotate(glm::mat4(), 45.0f, glm::vec3(0.0f, 0.0f, 1.0f));
    //windowSpaceTransform *= glm::translate(glm::mat4(), glm::vec3(-0.1f, -0.05f, 0.0f));
    glm::mat4 windowSpaceTransform = glm::rotate(glm::mat4(), 0.0f, glm::vec3(0.0f, 0.0f, 1.0f));
    windowSpaceTransform *= glm::translate(glm::mat4(), glm::vec3(0.0f, 0.0f, 0.0f));

    //float particleMinVel = 0.4f;
    //float particleMaxVel = 1.0f;
    float particleMinVel = 0.2f;
    float particleMaxVel = 0.7f;

    //// bar on the left and emitting up and right
    //glm::vec2 bar1P1(-0.8f, -0.8f);
    //glm::vec2 bar1P2(-0.8f, -0.4f);
    //glm::vec2 emitDir1(+1.0f, +0.6f);
    //ParticleEmitterBar::SHARED_PTR barEmitter1 = std::make_shared<ParticleEmitterBar>(bar1P1, bar1P2, emitDir1, particleMinVel, particleMaxVel);
    //barEmitter1->SetTransform(windowSpaceTransform);
    //particleResetter->AddEmitter(barEmitter1);

    //// bar on the right and emitting up and left
    //glm::vec2 bar2P1 = glm::vec2(+0.8f, -0.8f);
    //glm::vec2 bar2P2 = glm::vec2(+0.8f, -0.4f);
    //glm::vec2 emitDir2 = glm::vec2(-1.0f, +1.2f);
    //ParticleEmitterBar::SHARED_PTR barEmitter2 = std::make_shared<ParticleEmitterBar>(bar2P1, bar2P2, emitDir2, particleMinVel, particleMaxVel);
    //barEmitter2->SetTransform(windowSpaceTransform);
    //particleResetter->AddEmitter(barEmitter2);

    //// bar on the top and emitting down
    //glm::vec2 bar3P1 = glm::vec2(-0.2f, +0.8f);
    //glm::vec2 bar3P2 = glm::vec2(+0.2f, +0.8f);
    //glm::vec2 emitDir3 = glm::vec2(-0.2f, -1.0f);
    //ParticleEmitterBar::SHARED_PTR barEmitter3 = std::make_shared<ParticleEmitterBar>(bar3P1, bar3P2, emitDir3, particleMinVel, particleMaxVel);
    //barEmitter3->SetTransform(windowSpaceTransform);
    //particleResetter->AddEmitter(barEmitter3);

    ////// a point emitter in the center putting particles out in all directions
    ////glm::vec2 point1Pos = glm::vec2(0.0f, 0.0f);
    ////ParticleEmitterPoint::SHARED_PTR pointEmitter1 = std::make_shared<ParticleEmitterPoint>(point1Pos, particleMinVel, particleMaxVel);
    ////pointEmitter1->SetTransform(windowSpaceTransform);
    ////particleResetter->AddEmitter(pointEmitter1);

    // two thick bars emitting at each other

    // bar on the left and emitting right
    glm::vec2 bar1P1(-0.8f, -0.8f);
    glm::vec2 bar1P2(-0.8f, +0.8f);
    glm::vec2 emitDir1(+1.0f, +0.0f);
    ParticleEmitterBar::SHARED_PTR barEmitter1 = std::make_shared<ParticleEmitterBar>(bar1P1, bar1P2, emitDir1, particleMinVel, particleMaxVel);
    barEmitter1->SetTransform(windowSpaceTransform);
    particleResetter->AddEmitter(barEmitter1);

    //// bar on the right and emitting left
    //glm::vec2 bar2P1 = glm::vec2(+0.8f, -0.3f);
    //glm::vec2 bar2P2 = glm::vec2(+0.8f, +0.3f);
    //glm::vec2 emitDir2 = glm::vec2(-1.0f, +0.0f);
    //ParticleEmitterBar::SHARED_PTR barEmitter2 = std::make_shared<ParticleEmitterBar>(bar2P1, bar2P2, emitDir2, particleMinVel, particleMaxVel);
    //barEmitter2->SetTransform(windowSpaceTransform);
    //particleResetter->AddEmitter(barEmitter2);
}

#include "Include/Buffers/BvhNode.h"

/*------------------------------------------------------------------------------------------------
Description:
    Governs window creation, the initial OpenGL configuration (face culling, depth mask, even
    though this is a 2D demo and that stuff won't be of concern), the creation of geometry, and
    the creation of a texture.
Parameters: None
Returns:    None
Creator:    John Cox (3-7-2016)
------------------------------------------------------------------------------------------------*/
void Init()
{
    // this OpenGL setup stuff is so that the frame rate text renders correctly
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glDepthRange(0.0f, 1.0f);

    // inactive particle Z = -0.6   alpha = 0
    // active particle Z = -0.7     alpha = 1
    // polygon fragment Z = -0.8    alpha = 1
    // Note: The blend function is done via glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA).  
    // The first argument is the scale factor for the source color (presumably the existing 
    // fragment color in the frame buffer) and the second argument is the scale factor for the 
    // destination color (presumably the color of the fragment that is being added).  The second 
    // argument ("one minus source alpha") means that, when any color is being added, the 
    // resulting color will be "(existingFragmentAlpha * existingFragmentColor) - 
    // (addedFragmentAlpha * addedFragmentColor)".  
    // Also Note: If the color furthest from the camera is black (vec4(0,0,0,0)), then any 
    // color on top of it will end up as (using the equation) "vec4(0,0,0,0) - whatever", which 
    // is clamped at 0.  So put the opaque (alpha=1) furthest from the camera (this demo is 2D, 
    // so make it a lower Z).  The depth range is 0-1, so the lower Z limit is -1.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    ShaderStorage &shaderStorageRef = ShaderStorage::GetInstance();

    // FreeType initialization
    std::string freeTypeShaderKey = "freetype";
    shaderStorageRef.NewShader(freeTypeShaderKey);
    shaderStorageRef.AddAndCompileShaderFile(freeTypeShaderKey, "Shaders/Render/FreeType.vert", GL_VERTEX_SHADER);
    shaderStorageRef.AddAndCompileShaderFile(freeTypeShaderKey, "Shaders/Render/FreeType.frag", GL_FRAGMENT_SHADER);
    shaderStorageRef.LinkShader(freeTypeShaderKey);
    GLuint freeTypeProgramId = shaderStorageRef.GetShaderProgram(freeTypeShaderKey);
    gTextAtlases.Init("ThirdParty/freetype-2.6.1/FreeSans.ttf", freeTypeProgramId);



    // TODO:
    // - changes to SSBOs:
    //      - create an "SSBO storage" object (many of the SSBOs are based off the number of particles or the number of collidable polygons, and several are used in multiple shader controllers, and they reside on the GPU anyway, not in system memory (that is, "owned" by the GPU instead of by the code that uses it), so it could be useful to have them all stored in a single object
    //      - all SSBOs shall have a debug getter that binds a map to system memory, copies the data into a std::vector<...>, and returns a const reference to that data; rather than have the shader controllers do this, it will be better for individual SSBOs be capable of gathering this info so that the shader controller does not need to concern itself with the matter
    //      - all buffers shall have "num current items" variables in the buffer
    //      - all "num items" uniforms shall be changed to "buffer size"
    //      - Note: Let the atomic counter remain a singleton; it's not an SSBO, so it iis the odd man out and I feel okay leaving it as is
    // - changes to shader controllers
    //      - create a single "ShaderControllers" object that governs creation of, retrieval of, and disposal of shader controllers
    //      - takes the "SSBO storage" object as an argument
    //      - this will further cleanup main.cpp
    //      - remove "particle-particle collisions" and "particle-polygon collisions" 
    //      - new shader controllers
    //          - generate particle BVH (uses particle prefix scan SSBO, particle sorting data SSBO, particle BVH node SSBO)
    //          - generate collidable polygon BVH (uses polygon prefix scan SSBO, polygon sorting data SSBO, polygon BVH node SSBO)
    //          - particle-particle collisions (uses particle BVH SSBO, potential particle-particle collisions SSBO)
    //          - particle-polygon collisions (uses particle BVH SSBO, collidable polygon BVH SSBO, potential particle-polygon collisions SSBO)
    //          - Change "FreeTypeEncapsulated" into a shader controller called "TextRendering"
    // - new "collidable polygon" structure has vertex positions and a single normal for the polygon (generating polygon geometry will still use MyVertex structures)
    // - the new "SSBO Storage" will be able to launch a compute shader that will set all the "num current items" variables to 0
    // - particle updating will still count how many particles are active with the atomic counter, but will also increment the "num active particles" for compute-only purposes
    // - particle prefix scan and particle sorting will still operate over all data so that newly active and newly inactive particles will be put in their proper place
    // - "guarantee sorting data uniqueness" 
    //      - will still run so that two particles with the same Morton Code don't cause trouble
    //      - will also atomically increment "num current items" if the sorting data is not maximum integer
    // - particle BVH generation will operate over "num current items" only
    // - ditto for collidable polygon BVH generation

    int workGroupSizes[3] = { 0 };
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 0, &workGroupSizes[0]);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 1, &workGroupSizes[1]);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_SIZE, 2, &workGroupSizes[2]);
    int workGroupCounts[3] = { 0 };
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 0, &workGroupCounts[0]);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 1, &workGroupCounts[1]);
    glGetIntegeri_v(GL_MAX_COMPUTE_WORK_GROUP_COUNT, 2, &workGroupCounts[2]);


    // Note: Compute headers with #define'd buffer binding locations makes it easy for the 
    // ParallelSort compute controller's shaders to access originalData's data without 
    // needing to pass the SSBO into it.  GPU computing in multiple steps creates coupling 
    // between the SSBOs and the shaders, but the compute headers lessen the coupling that needs 
    // to happen on the CPU side.
    particleBuffer = std::make_shared<ParticleSsbo>(MAX_PARTICLE_COUNT);
    
    // mass, collision radius, etc.
    particlePropertiesBuffer = std::make_shared<ParticlePropertiesSsbo>();

    // for resetting particles
    // Note: Put the bar emitters across from each and spraying particles toward each other and 
    // up so that the particles collide near the middle with a slight upward velocity.
    particleResetter = std::make_shared<ShaderControllers::ParticleReset>(particleBuffer);
    GenerateParticleEmitters();

    // for moving particles
    particleUpdater = std::make_shared<ShaderControllers::ParticleUpdate>(particleBuffer);

    // for sorting, detecting collisions between, and resolving said collisions between particles
    particleCollisions = std::make_shared<ShaderControllers::ParticleParticleCollisions>(particleBuffer, particlePropertiesBuffer);

    // for drawing particles
    particleRenderer = std::make_shared<ShaderControllers::RenderParticles>();

    particleGeometryCollisions = std::make_shared<ShaderControllers::ParticlePolygonCollisions>("Blender3DStuff/airfoil.obj", particleBuffer);

    // for drawing non-particle things
    geometryRenderer = std::make_shared<ShaderControllers::RenderGeometry>();


    // the timer will be used for framerate calculations
    gTimer.Start();
}

/*------------------------------------------------------------------------------------------------
Description:
    Updates particle positions, generates the quad tree for the particles' new positions, and 
    commands a new draw.
Parameters: None
Returns:    None
Exception:  Safe
Creator:    John Cox (1-2-2017)
------------------------------------------------------------------------------------------------*/
void UpdateAllTheThings()
{
    using namespace std::chrono;
    steady_clock::time_point start = steady_clock::now();
    
    // just hard-code it for this demo
    float deltaTimeSec = 0.01f;

    particleResetter->ResetParticles(40);
    particleUpdater->Update(deltaTimeSec);

    bool withProfiling = false;
    bool generateGeometry = false;
    particleCollisions->DetectAndResolve(withProfiling, generateGeometry);
    if (gCheckSort && (gFrameCount % 60 == 0))
    {
        unsigned int numOutOfOrder = 0;
        unsigned int numDuplicates = 0;
        bool sortOk = particleCollisions->CheckSortingData(numOutOfOrder, numDuplicates);
        printf("sort check at frame %u: %s (keys out of order: %u, particles lost to duplicates: %u)\n",
            gFrameCount, sortOk ? "OK" : "BROKEN", numOutOfOrder, numDuplicates);
    }
    particleGeometryCollisions->DetectAndResolve(withProfiling);


    ShaderControllers::WaitOnQueuedSynchronization();






    // tell glut to call this display() function again on the next iteration of the main loop
    // Note: https://www.opengl.org/discussion_boards/showthread.php/168717-I-dont-understand-what-glutPostRedisplay()-does
    // Also Note: This display() function will also be registered to run if the window is moved
    // or if the viewport is resized.  If glutPostRedisplay() is not called, then as long as the
    // window stays put and doesn't resize, display() won't be called again (tested with 
    // debugging).
    // Also Also Note: It doesn't matter where this is called in this function.  It sets a flag
    // for glut's main loop and doesn't actually call the registered display function, but I 
    // got into the habbit of calling it at the end.
    glutPostRedisplay();

    steady_clock::time_point end = steady_clock::now();
    //std::cout << "UpdateAllTheThings(): " << duration_cast<milliseconds>(end - start).count() << " milliseconds" << std::endl;
}

/*------------------------------------------------------------------------------------------------
Description:
    This is the rendering function.  It tells OpenGL to clear out some color and depth buffers,
    to set up the data to draw, to draw than stuff, and to report any errors that it came across.
    This is not a user-called function.

    This function is registered with glutDisplayFunc(...) during glut's initialization.
Parameters: None
Returns:    None
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
void Display()
{
    using namespace std::chrono;
    steady_clock::time_point start = steady_clock::now();

    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepth(1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    particleRenderer->Render(particleBuffer);
    //geometryRenderer->Render(particleCollisions->GetParticleVelocityVectorSsbo());
    geometryRenderer->Render(particleCollisions->GetParticleBoundingBoxSsbo());
    geometryRenderer->Render(particleGeometryCollisions->GetCollidableGeometrySsbo());
    //geometryRenderer->Render(particleGeometryCollisions->GetCollidableGeometryBoundingBoxesSsbo());
    //geometryRenderer->Render(particleGeometryCollisions->GetCollidableGeometryNormals());

    // draw the frame rate once per second in the lower left corner
    glUseProgram(ShaderStorage::GetInstance().GetShaderProgram("freetype"));

    GLfloat color[4] = { 0.5f, 0.5f, 0.0f, 1.0f };
    static const int FRAMERATE_STRING_SIZE = 32;
    char str[FRAMERATE_STRING_SIZE];
    static int elapsedFramesPerSecond = 0;
    static double elapsedTime = 0.0;
    static double frameRate = 0.0;
    elapsedFramesPerSecond++;
    elapsedTime += gTimer.Lap();
    if (elapsedTime > 1.0f)
    { 
        frameRate = (double)elapsedFramesPerSecond / elapsedTime;
        elapsedFramesPerSecond = 0;
        elapsedTime -= 1.0f;
    }
    snprintf(str, FRAMERATE_STRING_SIZE, "%.2lf", frameRate);

    // Note: The font textures' orgin is their lower left corner, so the "lower left" in screen 
    // space is just above [-1.0f, -1.0f].
    float xy[2] = { -0.99f, -0.99f };
    float scaleXY[2] = { 1.0f, 1.0f };

    // frame rate
    gTextAtlases.GetAtlas(48)->RenderText(str, xy, scaleXY, color);

    // now show number of active particles
    // Note: For some reason, lower case "i" seems to appear too close to the other letters.
    snprintf(str, FRAMERATE_STRING_SIZE, "active: %d", particleUpdater->NumActiveParticles());
    float numActiveParticlesXY[2] = { -0.99f, +0.7f };
    gTextAtlases.GetAtlas(48)->RenderText(str, numActiveParticlesXY, scaleXY, color);


    // clean up bindings
    glUseProgram(0);
    glBindVertexArray(0);       // unbind this BEFORE the buffer
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // tell the GPU to swap out the displayed buffer with the one that was just rendered
    gFrameCount++;
    if (gMaxFrames > 0)
    {
        // progress for the test scripts; if the GPU locks up, the last line says how far it got
        if (gFrameCount % 10 == 0 || gFrameCount == 1)
        {
            printf("frame %u\n", gFrameCount);
            fflush(stdout);
        }

        if (gFrameCount >= gMaxFrames)
        {
            if (!gScreenshotPath.empty())
            {
                SaveScreenshotPpm(gScreenshotPath);
            }
            printf("Completed %u frames\n", gFrameCount);
            fflush(stdout);
            glutLeaveMainLoop();
        }
    }

    glutSwapBuffers();

    // the watchdog only needs to know that a frame got all the way through
    ReportProgress();
    if (gMaxSeconds > 0 && MillisecondsSinceStart() >= static_cast<long long>(gMaxSeconds) * 1000)
    {
        printf("Reached the %u second limit after %u frames\n", gMaxSeconds, gFrameCount);
        fflush(stdout);
        glutLeaveMainLoop();
    }

    steady_clock::time_point end = steady_clock::now();
    //std::cout << "Display(): " << duration_cast<milliseconds>(end - start).count() << " milliseconds" << std::endl;
}

/*------------------------------------------------------------------------------------------------
Description:
    Tell's OpenGL to resize the viewport based on the arguments provided.  This is an 
    opportunity to call glViewport or glScissor to keep up with the change in size.
    
    This is not a user-called function.  It is registered with glutReshapeFunc(...) during 
    glut's initialization.
Parameters:
    w   The width of the window in pixels.
    h   The height of the window in pixels.
Returns:    None
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
void Reshape(int w, int h)
{
    glViewport(0, 0, w, h);
}

/*------------------------------------------------------------------------------------------------
Description:
    Executes when the user presses a key on the keyboard.

    This is not a user-called function.  It is registered with glutKeyboardFunc(...) during
    glut's initialization.

    Note: Although the x and y arguments are for the mouse's current position, this function does
    not respond to mouse presses.
Parameters:
    key     The ASCII code of the key that was pressed (ex: ESC key is 27)
    x       The horizontal viewport coordinates of the mouse's current position.
    y       The vertical window coordinates of the mouse's current position
Returns:    None
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
void Keyboard(unsigned char key, int x, int y)
{
    // this statement is mostly to get ride of an "unreferenced parameter" warning
    printf("keyboard: x = %d, y = %d\n", x, y);
    switch (key)
    {
    case 27:
    {
        // ESC key
        glutLeaveMainLoop();
        return;
    }
    default:
        break;
    }
}

/*------------------------------------------------------------------------------------------------
Description:
    I don't know what this does, but I've kept it around since early times, and this was the 
    comment given with it:
    
    "Called before FreeGLUT is initialized. It should return the FreeGLUT display mode flags 
    that you want to use. The initial value are the standard ones used by the framework. You can 
    modify it or just return you own set.  This function can also set the width/height of the 
    window. The initial value of these variables is the default, but you can change it."
Parameters:
    displayMode     ??
    width           ??
    height          ??
Returns:
    ??what??
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
unsigned int Defaults(unsigned int displayMode, int &width, int &height) 
{
    // this statement is mostly to get ride of an "unreferenced parameter" warning
    printf("Defaults: width = %d, height = %d\n", width, height);
    return displayMode; 
}

/*------------------------------------------------------------------------------------------------
Description:
    Cleans up GPU memory.  This might happen when the processes die, but be a good memory steward
    and clean up properly.

    Note: A big program would have the textures, program IDs, buffers, and other things 
    encapsulated somewhere, and each other those would do the cleanup, but in this barebones 
    demo, I can just clean up everything here.
Parameters: None
Returns:    None
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
void CleanupAll()
{
}

/*------------------------------------------------------------------------------------------------
Description:
    Program start and end.
Parameters:
    argc    The number of strings in argv.
    argv    A pointer to an array of null-terminated, C-style strings.
Returns:
    0 if program ended well, which it always does or it crashes outright, so returning 0 is fine
Creator:    John Cox (2-13-2016)
------------------------------------------------------------------------------------------------*/
int main(int argc, char *argv[])
{
    // print each line as soon as it's written, even when output goes to a file or a pipe, so 
    // that the log shows how far the program got if it hangs
    setvbuf(stdout, nullptr, _IOLBF, BUFSIZ);
    setvbuf(stderr, nullptr, _IONBF, 0);

    printf("Starting: creating the window and OpenGL context\n");
    glutInit(&argc, argv);

    // glutInit(...) removes the arguments it understands, so whatever is left is ours
    for (int argIndex = 1; argIndex < argc; argIndex++)
    {
        std::string arg = argv[argIndex];
        if (arg == "--frames" && argIndex + 1 < argc)
        {
            gMaxFrames = (unsigned int)strtoul(argv[++argIndex], nullptr, 10);
        }
        else if (arg == "--screenshot" && argIndex + 1 < argc)
        {
            gScreenshotPath = argv[++argIndex];
        }
        else if (arg == "--watchdog" && argIndex + 1 < argc)
        {
            gWatchdogSeconds = (unsigned int)strtoul(argv[++argIndex], nullptr, 10);
        }
        else if (arg == "--check-sort")
        {
            gCheckSort = true;
        }
        else if (arg == "--seconds" && argIndex + 1 < argc)
        {
            gMaxSeconds = (unsigned int)strtoul(argv[++argIndex], nullptr, 10);
        }
        else
        {
            printf("Unknown argument '%s'\n", arg.c_str());
            printf("Usage: %s [--frames N] [--screenshot FILE.ppm] [--watchdog SECONDS] [--seconds N] [--check-sort]\n", argv[0]);
            return 1;
        }
    }

    int width = 500;
    int height = 500;
    unsigned int displayMode = GLUT_DOUBLE | GLUT_ALPHA | GLUT_DEPTH | GLUT_STENCIL;
    displayMode = Defaults(displayMode, width, height);

    glutInitDisplayMode(displayMode);
    glutInitContextVersion(4, 5);
    glutInitContextProfile(GLUT_CORE_PROFILE);

    // enable this for automatic message reporting (see OpenGlErrorHandling.cpp)
//#define DEBUG
#ifdef DEBUG
    glutInitContextFlags(GLUT_DEBUG);
#endif

    glutInitWindowSize(width, height);
    glutInitWindowPosition(300, 200);
    int window = glutCreateWindow(argv[0]);

#ifdef _WIN32
    glload::LoadTest glLoadGood = glload::LoadFunctions();
    // ??check return value??
#else
    // core profile contexts need this or GLEW skips most of the 3.x/4.x entry points
    glewExperimental = GL_TRUE;
    GLenum glewStatus = glewInit();
    glGetError();   // glewInit() can leave a harmless GL_INVALID_ENUM behind in core profile
    if (glewStatus != GLEW_OK)
    {
        printf("glewInit() failed: %s\n", (const char *)glewGetErrorString(glewStatus));
        return 1;
    }
    printf("OpenGL renderer: %s\n", (const char *)glGetString(GL_RENDERER));
    printf("OpenGL version:  %s\n", (const char *)glGetString(GL_VERSION));
#endif

    glutSetOption(GLUT_ACTION_ON_WINDOW_CLOSE, GLUT_ACTION_CONTINUE_EXECUTION);

    // Note: Compute shaders require at least OpenGL 4.3, but I'm pushing this to OpenGL 4.5 
    // anyway.  This is an old check from a tutorial that I never bothered to change until 
    // now (4-1-2017).
    int requiredMajorVersion = 4;
    int requiredMinorVersion = 5;
#ifdef _WIN32
    int actualMajorVersion = glload::GetMajorVersion();
    int actualMinorVersion = glload::GetMinorVersion();
    bool versionGood = glload::IsVersionGEQ(requiredMajorVersion, requiredMinorVersion);
#else
    int actualMajorVersion = 0;
    int actualMinorVersion = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &actualMajorVersion);
    glGetIntegerv(GL_MINOR_VERSION, &actualMinorVersion);
    bool versionGood = (actualMajorVersion > requiredMajorVersion) ||
        (actualMajorVersion == requiredMajorVersion && actualMinorVersion >= requiredMinorVersion);
#endif
    if (!versionGood)
    {
        printf("Your OpenGL version is %i, %i. You must have at least OpenGL %d.%d to run this tutorial.\n",
            actualMajorVersion, actualMinorVersion, requiredMajorVersion, requiredMinorVersion);
        glutDestroyWindow(window);
        return 0;
    }

#ifdef _WIN32
    if (glext_ARB_debug_output)
#else
    if (GLEW_ARB_debug_output || GLEW_KHR_debug)
#endif
    {
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS_ARB);
        glDebugMessageCallback(DebugFunc, (void*)15);
    }

    // start the watchdog before Init(), because Init() already runs compute shaders (the 
    // collidable polygon BVH is built there)
    ReportProgress();
    if (gWatchdogSeconds > 0)
    {
        printf("Watchdog on: the program kills itself if a frame takes over %u seconds (--watchdog 0 turns it off)\n", gWatchdogSeconds);
        fflush(stdout);
        std::thread(WatchdogThread).detach();
    }

    printf("Compiling shaders and building buffers\n");
    Init();
    ReportProgress();
    printf("Running the simulation\n");

    glutIdleFunc(UpdateAllTheThings);
    glutDisplayFunc(Display);
    glutReshapeFunc(Reshape);
    glutKeyboardFunc(Keyboard);
    glutMainLoop();

    CleanupAll();

    return 0;
}