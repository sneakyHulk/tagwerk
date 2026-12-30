#include "platform.h"
#include "style.h"
#include "download.h"
#include "mensa.h"
#include "log.h"
#include "ui.h"

#include <GLFW/glfw3.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace
{
    std::string dataPath()
    {
        if (const char* own = std::getenv("TAGWERK_DATEN")) // für Tests
            return own;
        return TAGWERK_DATA_DIR;
    }

    ImFont* loadFont(std::initializer_list<const char*> paths)
    {
        for (const char* path : paths)
            if (std::filesystem::exists(path))
                return ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 16);
        return ImGui::GetIO().Fonts->AddFontDefault();
    }

    // Benutzt eine vorhandene Textur weiter, sonst entsteht eine neue.
    ImTextureID uploadFrame(const tagwerk::Frame& f, ImTextureID old)
    {
        GLuint texture = GLuint(old);
        if (!texture)
            glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, f.width, f.height, 0, GL_BGRA, GL_UNSIGNED_BYTE, f.bgra.data());
        return ImTextureID(texture);
    }

    // Für Prüfungen: erkennt den Inhalt einer Bilddatei wie die Kamera.
    int scanFile(const char* path)
    {
        const tagwerk::Scan scan = tagwerk::createPlatform()->scanImageFile(path);
        std::printf("Barcode: %s\nBild: ", scan.barcode.c_str());
        for (const std::string& label : scan.labels)
            std::printf("%s ", label.c_str());
        std::printf("-> %s\nText:", tagwerk::foodForLabels(scan.labels).c_str());
        for (const tagwerk::TextBox& t : scan.text)
            std::printf(" [%s]", t.text.c_str());
        if (const auto n = tagwerk::readLabel(scan.text))
            std::printf("\nNährwerte: %.1f kcal, %.1f g Eiweiß", n->kcal, n->protein);
        std::printf("\nSchriftzug: %s\n", tagwerk::readHeadline(scan.text).c_str());
        return 0;
    }

    // Für Prüfungen: aktuelles Fensterbild als PPM speichern.
    void writeImage(const std::string& path, int w, int h)
    {
        std::vector<unsigned char> px(size_t(w) * size_t(h) * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        std::ofstream f(path, std::ios::binary);
        f << "P6\n" << w << ' ' << h << "\n255\n";
        for (int y = h - 1; y >= 0; --y)
            f.write(reinterpret_cast<const char*>(&px[size_t(y) * size_t(w) * 3]), w * 3);
    }
}

// Aufruf zum Prüfen: tagwerk --erkennen foto.jpg, --kassenzettel foto.jpg, --mensazettel foto.jpg, oder tagwerk --bild datei.ppm [Seite 0-7] [Übung 0-5 oder Mahlzeit 0-9] [Sekunde der Animation]
int main(int argc, char** argv)
{
    if (argc == 3 && std::string(argv[1]) == "--erkennen")
        return scanFile(argv[2]);
    if (argc == 3 && std::string(argv[1]) == "--mensazettel")
    {
        const auto receipt = tagwerk::readMensaReceipt(tagwerk::createPlatform()->scanImageFile(argv[2], true).text);
        for (const auto& item : receipt.items)
            std::printf("%6.2f  %4.0f g  %s\n", item.price, item.grams, item.name.c_str());
        std::printf("Gesamt %.2f\n", receipt.total);
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "--kassenzettel")
    {
        for (const auto& item : tagwerk::readReceipt(tagwerk::createPlatform()->scanImageFile(argv[2], true).text))
            std::printf("%6.2f  %s\n", item.price, item.name.c_str());
        return 0;
    }
    const bool snapshot = argc >= 3 && std::string(argv[1]) == "--bild";
    if (!snapshot)
    {
        tagwerk::openLog(dataPath() + "/log/log.txt");
        tagwerk::logCrashes();
        tagwerk::logLine("App gestartet, gebaut " __DATE__ " " __TIME__);
    }

    glfwSetErrorCallback([](int code, const char* text) { tagwerk::logLine("Fenster-Fehler " + std::to_string(code) + ": " + text); });
    if (!glfwInit())
        return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, snapshot ? GLFW_FALSE : GLFW_TRUE);
    GLFWwindow* window = glfwCreateWindow(1080, 860, "Tagwerk", nullptr, nullptr);
    if (!window)
    {
        glfwTerminate();
        return 1;
    }
    glfwSetWindowSizeLimits(window, 380, 480, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    // Komma als Dezimalzeichen in den Eingabefeldern
    if (std::setlocale(LC_NUMERIC, "de_DE.UTF-8"))
        ImGui::GetPlatformIO().Platform_LocaleDecimalPoint = ',';
    tagwerk::applyStyle();
    tagwerk::Fonts fonts;
    fonts.regular = loadFont({"/System/Library/Fonts/Supplemental/Arial.ttf",
                              "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "C:/Windows/Fonts/arial.ttf"});
    fonts.bold = loadFont({"/System/Library/Fonts/Supplemental/Arial Bold.ttf",
                           "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", "C:/Windows/Fonts/arialbd.ttf"});
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 150");

    tagwerk::Store store(dataPath(), tagwerk::todayLocal());
    const std::string message = store.load();
    store.save(true); // Übungen, Mahlzeiten und Sportarten stehen so von Anfang an im Datenordner
    // Vor glfwTerminate() abbauen, damit die Kamera sicher aus ist.
    const auto platform = tagwerk::createPlatform();
    auto uiOwner = std::make_unique<tagwerk::Ui>(store, fonts, message, platform, uploadFrame);
    tagwerk::Ui& ui = *uiOwner;
    if (!snapshot)
    {
        ui.useCloud(tagwerk::cloudHooks(platform, "Mac"));
        ui.onSound([platform](tagwerk::Sound sound) { platform->playSound(sound); });
    }
    if (snapshot && argc >= 4)
        ui.show(tagwerk::Page(std::clamp(std::atoi(argv[3]), 0, 7)), argc >= 5 ? std::clamp(std::atoi(argv[4]), 0, 5) : -1);

    if (snapshot && argc == 5 && std::string(argv[3]) == "7")
        ui.showRecipe(std::atoi(argv[4]));

    for (int frame = 0; !glfwWindowShouldClose(window); ++frame)
    {
        if (snapshot)
        {
            glfwPollEvents();
            glfwSetTime((argc >= 6 ? std::atof(argv[5]) : 0) + frame * 0.001);
        }
        else
            glfwWaitEventsTimeout(ui.animating() ? 1.0 / 60 : 0.1);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ui.draw();
        ImGui::Render();
        int w = 0, h = 0;
        glfwGetFramebufferSize(window, &w, &h);
        glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (snapshot && frame == 10)
        {
            writeImage(argv[2], w, h);
            break;
        }
        glfwSwapBuffers(window);
    }

    if (!snapshot)
    {
        glfwHideWindow(window); // die letzten Änderungen gehen noch zum Server
        ui.finishCloud();
    }
    uiOwner.reset();
    tagwerk::finishDownloads();
    tagwerk::logLine("App beendet");
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
