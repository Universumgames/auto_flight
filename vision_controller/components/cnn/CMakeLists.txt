
if (NOT NATIVE_BUILD)
    FILE(GLOB cnn_srcs "*.cpp")

    idf_component_register(
            SRCS ${cnn_srcs} "${CMAKE_CURRENT_BINARY_DIR}/model_data.cc"
            INCLUDE_DIRS "." "${CMAKE_CURRENT_BINARY_DIR}"
            REQUIRES freertos esp_timer flight_com camera cam_com
    )

    # Generates model_data.h / model_data.cc (g_model, kLabels) from the trained int8 model in
    # embedded_vision_training (see model_artifact/export; `make pipeline` there produces the
    # model). Written to this component's binary dir, which is a public include dir above.
    get_filename_component(CNN_TRAINING_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../embedded_vision_training" ABSOLUTE)
    # Model name as written by embedded_vision_training (ExperimentConfig.model_name): the kaggle dataset slug with '/' -> '_'.
    set(CNN_MODEL_NAME "warcoder_flamevision-dataset-for-wildfire-classification" CACHE STRING
            "Model in embedded_vision_training/models to embed (without extension)")
    # The metadata json holds the labels and the path of the .tflite file; the .tflite is only listed
    # here so the export reruns when it changes.
    set(CNN_MODEL_METADATA "${CNN_TRAINING_DIR}/models/${CNN_MODEL_NAME}.json")
    set(CNN_MODEL_TFLITE "${CNN_TRAINING_DIR}/models/${CNN_MODEL_NAME}.tflite")
    # The exporter package is stdlib only, so any python3 runs it, no venv needed.
    file(GLOB_RECURSE CNN_MODEL_EXPORT CONFIGURE_DEPENDS "${CNN_TRAINING_DIR}/model_artifact/*.py")
    set(CNN_MODEL_OUT "${CMAKE_CURRENT_BINARY_DIR}/model_data.h" "${CMAKE_CURRENT_BINARY_DIR}/model_data.cc")

    foreach (input IN ITEMS "${CNN_MODEL_METADATA}" "${CNN_MODEL_TFLITE}")
        if (NOT EXISTS "${input}")
            message(FATAL_ERROR "cnn: ${input} not found, train and convert the model first "
                    "(make pipeline in embedded_vision_training)")
        endif ()
    endforeach ()

    # The generated ModelOpResolver registers the model's ops via the Add* methods of this
    # esp-tflite-micro's MicroMutableOpResolver (the exporter reads them from its headers).
    idf_component_get_property(CNN_TFLM_DIR espressif__esp-tflite-micro COMPONENT_DIR)
    if (NOT CNN_TFLM_DIR)
        message(FATAL_ERROR "cnn: esp-tflite-micro component not found (see idf_component.yml)")
    endif ()
    set(CNN_TFLM_HEADERS "${CNN_TFLM_DIR}/tensorflow/lite/micro/micro_mutable_op_resolver.h"
            "${CNN_TFLM_DIR}/tensorflow/lite/schema/schema_generated.h")

    # model::kMetadata is a CNNClassifierMetadata packet, the exporter writes it along flight_com's packet schema.
    idf_component_get_property(CNN_FLIGHT_COM_DIR flight_com COMPONENT_DIR)
    set(CNN_PACKET_SCHEMA "${CNN_FLIGHT_COM_DIR}/packets.jtd.json")

    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    # Run as module from the training dir, which puts the model_artifact package on sys.path.
    set(CNN_MODEL_GEN_CMD ${Python3_EXECUTABLE} -m model_artifact.export
            --model "${CNN_MODEL_METADATA}"
            --tflm-dir "${CNN_TFLM_DIR}"
            --packet-schema "${CNN_PACKET_SCHEMA}"
            --out "${CMAKE_CURRENT_BINARY_DIR}/model_data")
    # Also generate once at configure time, so the header exists as soon as the project is
    # loaded (IDEs like CLion resolve includes after a CMake reload, before any build).
    execute_process(COMMAND ${CNN_MODEL_GEN_CMD} WORKING_DIRECTORY "${CNN_TRAINING_DIR}"
            OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
    # Regenerates on build whenever the model, its metadata, the exporter or the tflm headers change.
    add_custom_command(
            OUTPUT ${CNN_MODEL_OUT}
            COMMAND ${CNN_MODEL_GEN_CMD}
            WORKING_DIRECTORY "${CNN_TRAINING_DIR}"
            DEPENDS "${CNN_MODEL_METADATA}" "${CNN_MODEL_TFLITE}" ${CNN_MODEL_EXPORT} ${CNN_TFLM_HEADERS}
                    "${CNN_PACKET_SCHEMA}" "${CNN_FLIGHT_COM_DIR}/gen_packets.py"
            COMMENT "Generating model_data.h/.cc from ${CNN_MODEL_NAME}.tflite"
    )
    add_custom_target(cnn_model_data DEPENDS ${CNN_MODEL_OUT})
    add_dependencies(${COMPONENT_LIB} cnn_model_data)
endif ()