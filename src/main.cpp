#include <iostream>
#include <gst/gst.h>
#include "Source.h"
#include "App.h"

int main(int argc, char *argv[]) {
    gst_init(&argc, &argv);

    App myApp;
    Source src1('f', "file1");
    Source src2('f', "file2");
    Source src3('f', "file3");
    Source src4('f', "file4");
    src1.setConf("location", "../video.mkv");
    src2.setConf("location", "../video.mkv");
    src3.setConf("location", "../video.mkv");
    src4.setConf("location", "../video.mkv");
    if (!myApp.addSource(src1)) std::cerr << "Error adding source1."<< std::endl;
    if (!myApp.addSource(src2)) std::cerr << "Error adding source2."<< std::endl;
    if (!myApp.addSource(src3)) std::cerr << "Error adding source3."<< std::endl;
    if (!myApp.addSource(src4)) std::cerr << "Error adding source4."<< std::endl;
    myApp.setTiler(1920, 1080, 2, 2);
    return myApp.run() ? 0 : 1;
}
