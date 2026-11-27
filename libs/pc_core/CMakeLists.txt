pc_add_library(pc_core TYPE SHARED
    SOURCES
        # Header mit Q_OBJECT muessen hier stehen, damit AUTOMOC sie findet.
        include/pc/core/ControlPointManager.h
        include/pc/core/CoordinateSystemManager.h
        include/pc/core/ReportManager.h
        include/pc/core/DataManager.h
        include/pc/core/ProjectTree.h
        include/pc/core/RegistrationManager.h
        include/pc/core/ScanStationManager.h
        include/pc/core/SectionManager.h
        include/pc/core/LineTrace.h
        include/pc/core/TileGrid.h
        include/pc/core/PointCount.h
        include/pc/core/PerfLog.h
        include/pc/core/TrashLog.h
        include/pc/core/CadManager.h
        include/pc/core/SelectionManager.h
        include/pc/core/SettingsRegistry.h
        include/pc/core/TargetManager.h
        include/pc/core/PointSelection.h
        include/pc/core/PointEdit.h
        include/pc/core/UndoStack.h
        include/pc/core/ViewManager.h
        src/ApplicationContext.cpp
        src/BestFit.cpp
        src/Classification.cpp
        src/ClassificationRun.cpp
        src/PointEdit.cpp
        src/PointCount.cpp
        src/PerfLog.cpp
        src/TrashLog.cpp
        src/Icp.cpp
        src/CommandRegistry.cpp
        src/ControlPointManager.cpp
        src/ReportManager.cpp
        src/CoordinateFile.cpp
        src/CoordinateFit.cpp
        src/CoordinateSystemManager.cpp
        src/Deblur.cpp
        src/HelpIndex.cpp
        src/DataManager.cpp
        src/DemoData.cpp
        src/ModuleManager.cpp
        src/Panorama.cpp
        src/PanoramaStore.cpp
        src/TargetMatching.cpp
        src/SectionManager.cpp
        src/LineTrace.cpp
        src/CadManager.cpp
        src/Octree.cpp
        src/Residency.cpp
        src/ResidencyControl.cpp
        src/NormalEstimation.cpp
        src/ProjectTree.cpp
        src/RegistrationManager.cpp
        src/ScanStationManager.cpp
        src/SettingsRegistry.cpp
        src/TargetDetect.cpp
        src/TargetManager.cpp
        src/TaskScheduler.cpp
        src/TransformationManager.cpp
        src/Translation.cpp
        src/UiCustomization.cpp
        src/UndoStack.cpp
        src/ViewManager.cpp
        src/SelectionManager.cpp
    PUBLIC  pc::pc_base Qt6::Core)

pc_add_test(test_pc_core pc::pc_core SOURCES tests/test_scanstations.cpp)
pc_add_test(test_projecttree pc::pc_core SOURCES tests/test_projecttree.cpp)
pc_add_test(test_octree pc::pc_core SOURCES tests/test_octree.cpp)
pc_add_test(test_pointcount pc::pc_core SOURCES tests/test_pointcount.cpp)
pc_add_test(test_perflog pc::pc_core SOURCES tests/test_perflog.cpp)
pc_add_test(test_commands pc::pc_core SOURCES tests/test_commands.cpp)
pc_add_test(test_registration pc::pc_core SOURCES tests/test_registration.cpp)
pc_add_test(test_targets pc::pc_core SOURCES tests/test_targets.cpp)
pc_add_test(test_targetdetect pc::pc_core SOURCES tests/test_targetdetect.cpp)
pc_add_test(test_residency pc::pc_core SOURCES tests/test_residency.cpp)
pc_add_test(test_classification pc::pc_core SOURCES tests/test_classification.cpp)
pc_add_test(test_classification_joint pc::pc_core SOURCES tests/test_classification_joint.cpp)
pc_add_test(test_pointedit pc::pc_core SOURCES tests/test_pointedit.cpp)
pc_add_test(test_linetrace pc::pc_core SOURCES tests/test_linetrace.cpp)
pc_add_test(test_tilegrid pc::pc_core SOURCES tests/test_tilegrid.cpp)
pc_add_test(test_normals pc::pc_core SOURCES tests/test_normals.cpp)
pc_add_test(test_panostore pc::pc_core SOURCES tests/test_panostore.cpp)
pc_add_test(test_targetmatch pc::pc_core SOURCES tests/test_targetmatch.cpp)
pc_add_test(test_coordfit pc::pc_core SOURCES tests/test_coordfit.cpp)
pc_add_test(test_translation pc::pc_core SOURCES tests/test_translation.cpp)
pc_add_test(test_panorama pc::pc_core SOURCES tests/test_panorama.cpp)
pc_add_test(test_deblur pc::pc_core SOURCES tests/test_deblur.cpp)
pc_add_test(test_uicustomization pc::pc_core SOURCES tests/test_uicustomization.cpp)
pc_add_test(test_helpindex pc::pc_core SOURCES tests/test_helpindex.cpp)
pc_add_test(test_bestfit pc::pc_core SOURCES tests/test_bestfit.cpp)
pc_add_test(test_icp pc::pc_core SOURCES tests/test_icp.cpp)
pc_add_test(test_coordfile pc::pc_core SOURCES tests/test_coordfile.cpp)
pc_add_test(test_undostack pc::pc_core SOURCES tests/test_undostack.cpp)
pc_add_test(test_viewmanager pc::pc_core SOURCES tests/test_viewmanager.cpp)
target_compile_definitions(test_helpindex PRIVATE PF_HELP_DIR="${CMAKE_SOURCE_DIR}/help")
