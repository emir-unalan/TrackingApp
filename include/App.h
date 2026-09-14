//
// Created by flood on 9/13/26.
//

#ifndef DEEPSTREAMJETSONAPP_APP_H
#define DEEPSTREAMJETSONAPP_APP_H
#include <vector>

#include "Source.h"

class App {
private:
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
    void run();
    void setTiler(int width, int height, int row, int col);
    bool addSource(Source& source);
};


#endif //DEEPSTREAMJETSONAPP_APP_H
