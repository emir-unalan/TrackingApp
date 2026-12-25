//
// Created by flood on 9/13/26.
//

#ifndef DEEPSTREAMJETSONAPP_APP_H
#define DEEPSTREAMJETSONAPP_APP_H
#include <vector>

#include "Source.h"

class App {
private:
    bool ready = false;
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
    App();
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;
    bool run();
    void setTiler(int width, int height, int row, int col);
    bool addSource(Source& source);
};


#endif //DEEPSTREAMJETSONAPP_APP_H
