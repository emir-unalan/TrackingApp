//
// Created by flood on 9/13/26.
//

#ifndef DEEPSTREAMJETSONAPP_APP_H
#define DEEPSTREAMJETSONAPP_APP_H
#include <string>
#include <vector>

#include "Source.h"

class App {
private:
    bool ready = false;
    bool display;
    int sourceCount;
    std::vector<GstElement*> sources;
    GMainLoop *loop;
    GstElement* pipeline;
    GstElement* streammux;
    GstElement* pgie;
    GstElement* tracker;
    GstElement* tiler;
    GstElement* osd;
    GstElement* osdQ;
    GstElement* sink;
public:
    App(const std::string& inferConfig, bool display);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;
    bool run();
    bool addSource(Source& source);
};


#endif //DEEPSTREAMJETSONAPP_APP_H
