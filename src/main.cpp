#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <gst/gst.h>
#include "Source.h"
#include "App.h"

namespace fs = std::filesystem;

struct Options {
    std::string model;
    std::string output;
    bool display = true;
    std::vector<std::pair<char, std::string>> sources;
};

static void printUsage(std::ostream &out) {
    out << "Usage: deepstreamApp --model <name|folder> <sources> [--output <file.csv>] [--no-display]\n\n"
           "  --model <name|folder>  package built by tools/build_model.py (name: models/<name>)\n"
           "  --file <path>          video file\n"
           "  --rtsp <url>           RTSP stream\n"
           "  --camera <id>          CSI camera sensor id\n"
           "  --output <file.csv>    write tracked objects of every frame to a CSV file\n"
           "  --no-display           run without a window\n\n"
           "Sources can be repeated and mixed." << std::endl;
}

static bool parseOptions(int argc, char *argv[], Options &opts) {
    for (int i = 1; i < argc; i++) {
        const std::string arg = argv[i];
        if (arg == "--no-display") {
            opts.display = false;
            continue;
        }
        if (arg != "--model" && arg != "--output" && arg != "--file" && arg != "--rtsp" && arg != "--camera") {
            std::cerr << "[Tracking App] Unknown option: " << arg << std::endl;
            return false;
        }
        if (++i >= argc) {
            std::cerr << "[Tracking App] Missing value for " << arg << std::endl;
            return false;
        }
        const std::string value = argv[i];
        if (arg == "--model") opts.model = value;
        else if (arg == "--output") opts.output = value;
        else if (arg == "--file") {
            if (!fs::is_regular_file(value)) {
                std::cerr << "[Tracking App] Video not found: " << value << std::endl;
                return false;
            }
            opts.sources.emplace_back('f', value);
        }
        else if (arg == "--rtsp") opts.sources.emplace_back('r', value);
        else {
            if (value.empty() || value.size() > 2 || value.find_first_not_of("0123456789") != std::string::npos) {
                std::cerr << "[Tracking App] Camera id must be a number: " << value << std::endl;
                return false;
            }
            opts.sources.emplace_back('c', value);
        }
    }
    if (opts.model.empty() || opts.sources.empty()) {
        std::cerr << "[Tracking App] A model and at least one source are required." << std::endl;
        return false;
    }
    return true;
}

// A plain name is looked up in the project's models folder, next to build/.
static fs::path findInferConfig(const std::string &model) {
    fs::path package = model;
    if (model.find('/') == std::string::npos) {
        std::error_code ec;
        package = fs::read_symlink("/proc/self/exe", ec).parent_path().parent_path() / "models" / model;
    }
    return fs::absolute(package / "config_infer.txt");
}

int main(int argc, char *argv[]) {
    gst_init(&argc, &argv);

    if (argc == 2 && std::string(argv[1]) == "--help") {
        printUsage(std::cout);
        return 0;
    }
    Options opts;
    if (!parseOptions(argc, argv, opts)) {
        printUsage(std::cerr);
        return 2;
    }

    const fs::path config = findInferConfig(opts.model);
    if (!fs::is_regular_file(config)) {
        std::cerr << "[Tracking App] Model package not found: " << config.parent_path().string()
                  << "\nBuild it first: python3 tools/build_model.py -m <model.onnx>" << std::endl;
        return 2;
    }

    App myApp(config.string(), opts.display);
    if (!opts.output.empty() && !myApp.setOutput(opts.output)) {
        std::cerr << "[Tracking App] Output file could not be written: " << opts.output << std::endl;
        return 2;
    }
    std::vector<std::unique_ptr<Source>> sources;
    for (const auto &[type, value] : opts.sources) {
        const std::string name = "source_" + std::to_string(sources.size());
        auto source = std::make_unique<Source>(type, name.c_str());
        if (type == 'c') source->setConf("sensor-id", std::stoi(value));
        else source->setConf("location", value.c_str());
        if (!myApp.addSource(*source)) {
            std::cerr << "[Tracking App] Source could not be added: " << value << std::endl;
            return 1;
        }
        sources.push_back(std::move(source));
    }
    return myApp.run() ? 0 : 1;
}
