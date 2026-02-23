#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define MINIMP3_IMPLEMENTATION
#include "minimp3.h"
#include "minimp3_ex.h"
#include <opencv2/opencv.hpp>
#include <iostream>
#include <vector>
#include <cmath>
#include <Windows.h>
#include <commdlg.h>
#include <complex>
#include <algorithm>

const int SAMPLE_RATE = 44100;
const double DURATION_PER_PIXEL_COL = 0.05;
const int IMAGE_HEIGHT = 256;
const double MIN_FREQ = 200.0;
const double MAX_FREQ = 2000.0;

// ------------------ File Dialog ------------------
std::string openFileDialog() {
    OPENFILENAMEA ofn;
    char szFile[260] = { 0 };
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = "Audio Files\0*.WAV;*.MP3\0WAV Files\0*.WAV\0MP3 Files\0*.MP3\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFileTitle = NULL;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = NULL;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn) == TRUE) {
        return std::string(ofn.lpstrFile);
    }
    return std::string();
}

std::string saveFileDialog() {
    OPENFILENAMEA ofn;
    char szFile[260] = "decoded_image.png";
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = NULL;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile);
    ofn.lpstrFilter = "PNG Files\0*.PNG\0JPEG Files\0*.JPG\0BMP Files\0*.BMP\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFileTitle = NULL;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = NULL;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    ofn.lpstrDefExt = "png";
    if (GetSaveFileNameA(&ofn) == TRUE) {
        return std::string(ofn.lpstrFile);
    }
    return std::string();
}

// ------------------ Check File Extension ------------------
std::string getFileExtension(const std::string& filepath) {
    size_t dotPos = filepath.find_last_of(".");
    if (dotPos == std::string::npos) return "";

    std::string ext = filepath.substr(dotPos + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext;
}

// ------------------ Load MP3 File ------------------
bool loadMP3(const std::string& filepath, std::vector<float>& samples, int& sampleRate) {
    mp3dec_t mp3d;
    mp3dec_file_info_t info;

    if (mp3dec_load(&mp3d, filepath.c_str(), &info, NULL, NULL)) {
        return false;
    }

    sampleRate = info.hz;

    // Convert to mono if stereo
    size_t monoSamples = info.samples / info.channels;
    samples.resize(monoSamples);

    for (size_t i = 0; i < monoSamples; ++i) {
        float sum = 0.0f;
        for (int ch = 0; ch < info.channels; ++ch) {
            sum += info.buffer[i * info.channels + ch];
        }
        samples[i] = (sum / info.channels) / 32768.0f; // Normalize
    }

    free(info.buffer);
    return true;
}

// ------------------ Load Audio File (WAV or MP3) ------------------
bool loadAudioFile(const std::string& filepath, std::vector<float>& audioData, int& sampleRate) {
    std::string ext = getFileExtension(filepath);

    if (ext == "mp3") {
        cv::Mat loadingGui(200, 700, CV_8UC3, cv::Scalar(0, 0, 0));
        cv::putText(loadingGui, "LOADING MP3 FILE...", cv::Point(180, 100),
            cv::FONT_HERSHEY_SIMPLEX, 1, cv::Scalar(0, 255, 255), 2);
        cv::imshow("Loading Audio", loadingGui);
        cv::waitKey(1);

        bool success = loadMP3(filepath, audioData, sampleRate);
        cv::destroyWindow("Loading Audio");
        return success;
    }
    else if (ext == "wav") {
        drwav wav;
        if (!drwav_init_file(&wav, filepath.c_str(), NULL)) {
            return false;
        }

        sampleRate = wav.sampleRate;

        // Handle stereo to mono conversion
        drwav_uint64 totalSamples = wav.totalPCMFrameCount * wav.channels;
        std::vector<float> tempBuffer(totalSamples);
        drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount, tempBuffer.data());

        // Convert to mono if stereo
        if (wav.channels == 2) {
            audioData.resize(wav.totalPCMFrameCount);
            for (size_t i = 0; i < wav.totalPCMFrameCount; ++i) {
                audioData[i] = (tempBuffer[i * 2] + tempBuffer[i * 2 + 1]) / 2.0f;
            }
        }
        else {
            audioData = tempBuffer;
        }

        drwav_uninit(&wav);
        return true;
    }

    return false;
}

// ------------------ FFT for Frequency Analysis ------------------
void simpleFFT(const std::vector<float>& signal, std::vector<double>& magnitudes, int numFreqs) {
    int N = signal.size();
    magnitudes.resize(numFreqs, 0.0);

    for (int k = 0; k < numFreqs; ++k) {
        double real = 0.0;
        double imag = 0.0;
        double freq = MIN_FREQ + (k / (double)numFreqs) * (MAX_FREQ - MIN_FREQ);

        for (int n = 0; n < N; ++n) {
            double angle = -2.0 * CV_PI * freq * n / SAMPLE_RATE;
            real += signal[n] * cos(angle);
            imag += signal[n] * sin(angle);
        }

        magnitudes[k] = sqrt(real * real + imag * imag) / N;
    }
}

// ------------------ Decode Audio to Image ------------------
cv::Mat decodeAudioToImage(const std::vector<float>& audioData, cv::Mat& progressGui) {
    int samplesPerCol = static_cast<int>(SAMPLE_RATE * DURATION_PER_PIXEL_COL);
    int numCols = audioData.size() / samplesPerCol;

    if (numCols <= 0) {
        MessageBoxA(NULL, "AUDIO FILE TOO SHORT TO DECODE!", "ERROR", MB_ICONERROR);
        return cv::Mat();
    }

    cv::Mat decodedImage = cv::Mat::zeros(IMAGE_HEIGHT, numCols, CV_8UC1);

    for (int col = 0; col < numCols; ++col) {
        // ------------------ Progress Bar ------------------
        progressGui.setTo(cv::Scalar(0, 0, 0));
        cv::putText(progressGui, "DECODING AUDIO...", cv::Point(180, 50),
            cv::FONT_HERSHEY_SIMPLEX, 1, cv::Scalar(0, 255, 255), 2);

        double progress = (col / (double)numCols);
        int barWidth = static_cast<int>(progress * 600);
        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(50 + barWidth, 150), cv::Scalar(0, 255, 0), cv::FILLED);
        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(650, 150), cv::Scalar(255, 255, 255), 2);

        cv::putText(progressGui, std::to_string(int(progress * 100)) + " %", cv::Point(280, 180),
            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);

        cv::imshow("Decoding Audio Preview", progressGui);
        cv::waitKey(1);

        // ------------------ Extract Audio Segment ------------------
        int startIdx = col * samplesPerCol;
        int endIdx = std::min(startIdx + samplesPerCol, (int)audioData.size());
        std::vector<float> segment(audioData.begin() + startIdx, audioData.begin() + endIdx);

        // ------------------ Frequency Analysis ------------------
        std::vector<double> magnitudes;
        simpleFFT(segment, magnitudes, IMAGE_HEIGHT);

        // ------------------ Convert to Pixel Values ------------------
        for (int row = 0; row < IMAGE_HEIGHT; ++row) {
            double intensity = magnitudes[row] * 50000.0; // Amplification factor
            intensity = std::min(intensity, 255.0);
            decodedImage.at<uchar>(row, col) = static_cast<uchar>(intensity);
        }
    }

    return decodedImage;
}

// ------------------ Auto-detect and Extract Text from Image ------------------
std::string extractTextFromImage(const cv::Mat& image) {
    cv::Mat binary;
    cv::threshold(image, binary, 30, 255, cv::THRESH_BINARY);

    int whitePixels = cv::countNonZero(binary);
    double fillRatio = whitePixels / (double)(binary.rows * binary.cols);

    if (fillRatio < 0.01) {
        return "";
    }

    return "[TEXT DETECTED - Use OCR software for extraction]";
}

// ------------------ Detect if Audio Content ------------------
bool isAudioSpectrogram(const cv::Mat& image) {
    // Check if image has characteristic audio spectrogram pattern
    cv::Mat binary;
    cv::threshold(image, binary, 20, 255, cv::THRESH_BINARY);

    // Calculate variance across rows (spectrograms have high vertical variance)
    std::vector<double> rowMeans;
    for (int row = 0; row < binary.rows; ++row) {
        double mean = cv::mean(binary.row(row))[0];
        rowMeans.push_back(mean);
    }

    // Calculate variance
    double sum = 0.0;
    for (double val : rowMeans) sum += val;
    double mean = sum / rowMeans.size();

    double variance = 0.0;
    for (double val : rowMeans) {
        variance += (val - mean) * (val - mean);
    }
    variance /= rowMeans.size();

    // High variance indicates audio spectrogram
    return variance > 500.0;
}

// ------------------ Main ------------------
int main() {
    cv::Mat gui = cv::Mat::zeros(600, 800, CV_8UC3);

    while (true) {
        gui.setTo(cv::Scalar(20, 20, 20));
        cv::rectangle(gui, cv::Point(20, 20), cv::Point(780, 420), cv::Scalar(255, 0, 255), 2);
        cv::putText(gui, "GHOST SOUND DECODER", cv::Point(150, 80),
            cv::FONT_HERSHEY_SIMPLEX, 1.2, cv::Scalar(255, 0, 255), 2);

        cv::putText(gui, "[D] : DECODE AUDIO FILE", cv::Point(50, 180),
            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);
        cv::putText(gui, "[ESC] : EXIT", cv::Point(50, 240),
            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);

        cv::putText(gui, "Supports WAV and MP3 files", cv::Point(220, 320),
            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(100, 100, 100), 1);
        cv::putText(gui, "encoded by GHOST SOUND ENCODER", cv::Point(180, 345),
            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(100, 100, 100), 1);

        cv::imshow("GHOST Sound DECODER GUI", gui);
        char choice = cv::waitKey(0);

        if (choice == 27) break; // ESC

        if (choice == 'd' || choice == 'D') {
            // ------------------ Select Audio File ------------------
            std::string audioPath = openFileDialog();
            if (audioPath.empty()) continue;

            // ------------------ Load Audio File (WAV or MP3) ------------------
            std::vector<float> audioData;
            int sampleRate;

            if (!loadAudioFile(audioPath, audioData, sampleRate)) {
                MessageBoxA(NULL, "FAILED TO LOAD AUDIO FILE!\nMake sure it's a valid WAV or MP3 file.", "ERROR", MB_ICONERROR);
                continue;
            }

            // Display audio info
            std::string infoMsg = "Audio loaded successfully!\n\n";
            infoMsg += "Format: " + getFileExtension(audioPath) + "\n";
            infoMsg += "Sample Rate: " + std::to_string(sampleRate) + " Hz\n";
            infoMsg += "Duration: " + std::to_string(audioData.size() / sampleRate) + " seconds\n";
            infoMsg += "Samples: " + std::to_string(audioData.size()) + "\n\n";
            infoMsg += "Click OK to start decoding...";

            MessageBoxA(NULL, infoMsg.c_str(), "AUDIO INFO", MB_ICONINFORMATION);

            // ------------------ Decode Audio ------------------
            cv::Mat progressGui(200, 700, CV_8UC3);
            cv::Mat decodedImage = decodeAudioToImage(audioData, progressGui);
            cv::destroyWindow("Decoding Audio Preview");

            if (decodedImage.empty()) continue;

            // ------------------ Post-processing ------------------
            cv::Mat enhanced;
            decodedImage.convertTo(enhanced, -1, 1.5, 0); // Increase contrast
            cv::GaussianBlur(enhanced, enhanced, cv::Size(3, 3), 0.5);

            // ------------------ Detect Content Type ------------------
            std::string contentType = "UNKNOWN";
            std::string detectedText = extractTextFromImage(enhanced);
            bool isAudio = isAudioSpectrogram(enhanced);

            if (!detectedText.empty()) {
                contentType = "TEXT";
            }
            else if (isAudio) {
                contentType = "AUDIO SPECTROGRAM";
            }
            else {
                contentType = "IMAGE";
            }

            std::string typeMsg = "Detected content type: " + contentType;
            if (!detectedText.empty()) {
                typeMsg += "\n\n" + detectedText;
            }
            MessageBoxA(NULL, typeMsg.c_str(), "CONTENT DETECTION", MB_ICONINFORMATION);

            // ------------------ Display Result ------------------
            cv::Mat display;
            cv::resize(enhanced, display, cv::Size(), 2.0, 2.0, cv::INTER_NEAREST);

            // Add info overlay
            cv::Mat overlay = display.clone();
            cv::putText(overlay, "Content: " + contentType, cv::Point(10, 25),
                cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 0), 2);
            cv::putText(overlay, "Press 'S' to Save | ESC to Close", cv::Point(10, display.rows - 15),
                cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(255, 255, 0), 1);

            cv::namedWindow("DECODED IMAGE", cv::WINDOW_NORMAL);
            cv::imshow("DECODED IMAGE", overlay);

            while (true) {
                int key = cv::waitKey(0);

                if (key == 27) { // ESC
                    cv::destroyWindow("DECODED IMAGE");
                    break;
                }

                if (key == 's' || key == 'S') {
                    std::string savePath = saveFileDialog();
                    if (!savePath.empty()) {
                        if (cv::imwrite(savePath, enhanced)) {
                            MessageBoxA(NULL, ("IMAGE SAVED SUCCESSFULLY!\n\nSaved to: " + savePath).c_str(),
                                "SUCCESS", MB_ICONINFORMATION);
                        }
                        else {
                            MessageBoxA(NULL, "FAILED TO SAVE IMAGE!", "ERROR", MB_ICONERROR);
                        }
                    }
                }

                // Toggle between enhanced and overlay view
                if (key == 'v' || key == 'V') {
                    static bool showOverlay = true;
                    showOverlay = !showOverlay;
                    cv::imshow("DECODED IMAGE", showOverlay ? overlay : display);
                }
            }
        }
    }

    cv::destroyAllWindows();
    return 0;
}

// ++++++++++++++++++++++++++++++++ DECODER FOR AUDIO VEDIO AND IMAGE +++++++++++++++++++++++
//#define DR_WAV_IMPLEMENTATION
//#include "dr_wav.h"
//#define MINIMP3_IMPLEMENTATION
//#include "minimp3.h"
//#include "minimp3_ex.h"
//#define DR_MP3_IMPLEMENTATION
//#include "dr_mp3.h"
//#include <opencv2/opencv.hpp>
//#include <iostream>
//#include <vector>
//#include <cmath>
//#include <Windows.h>
//#include <commdlg.h>
//#include <complex>
//#include <algorithm>
//#include <lame/lame.h>  
//
//const int SAMPLE_RATE = 44100;
//const double DURATION_PER_PIXEL_COL = 0.05;
//const int IMAGE_HEIGHT = 256;
//const double MIN_FREQ = 200.0;
//const double MAX_FREQ = 2000.0;
//
//// ------------------ File Dialogs ------------------
//std::string openFileDialog() {
//    OPENFILENAMEA ofn;
//    char szFile[260] = { 0 };
//    ZeroMemory(&ofn, sizeof(ofn));
//    ofn.lStructSize = sizeof(ofn);
//    ofn.hwndOwner = NULL;
//    ofn.lpstrFile = szFile;
//    ofn.nMaxFile = sizeof(szFile);
//    ofn.lpstrFilter = "Audio Files\0*.WAV;*.MP3\0WAV Files\0*.WAV\0MP3 Files\0*.MP3\0All Files\0*.*\0";
//    ofn.nFilterIndex = 1;
//    ofn.lpstrFileTitle = NULL;
//    ofn.nMaxFileTitle = 0;
//    ofn.lpstrInitialDir = NULL;
//    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
//    if (GetOpenFileNameA(&ofn) == TRUE) {
//        return std::string(ofn.lpstrFile);
//    }
//    return std::string();
//}
//
//std::string saveImageDialog() {
//    OPENFILENAMEA ofn;
//    char szFile[260] = "decoded_image.png";
//    ZeroMemory(&ofn, sizeof(ofn));
//    ofn.lStructSize = sizeof(ofn);
//    ofn.hwndOwner = NULL;
//    ofn.lpstrFile = szFile;
//    ofn.nMaxFile = sizeof(szFile);
//    ofn.lpstrFilter = "PNG Files\0*.PNG\0JPEG Files\0*.JPG\0BMP Files\0*.BMP\0All Files\0*.*\0";
//    ofn.nFilterIndex = 1;
//    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
//    ofn.lpstrDefExt = "png";
//    if (GetSaveFileNameA(&ofn) == TRUE) {
//        return std::string(ofn.lpstrFile);
//    }
//    return std::string();
//}
//
//std::string saveAudioDialog() {
//    OPENFILENAMEA ofn;
//    char szFile[260] = "decoded_audio.wav";
//    ZeroMemory(&ofn, sizeof(ofn));
//    ofn.lStructSize = sizeof(ofn);
//    ofn.hwndOwner = NULL;
//    ofn.lpstrFile = szFile;
//    ofn.nMaxFile = sizeof(szFile);
//    ofn.lpstrFilter = "WAV Files\0*.WAV\0MP3 Files\0*.MP3\0All Files\0*.*\0";
//    ofn.nFilterIndex = 1;
//    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
//    ofn.lpstrDefExt = "wav";
//    if (GetSaveFileNameA(&ofn) == TRUE) {
//        return std::string(ofn.lpstrFile);
//    }
//    return std::string();
//}
//
//// ------------------ Utility Functions ------------------
//std::string getFileExtension(const std::string& filepath) {
//    size_t dotPos = filepath.find_last_of(".");
//    if (dotPos == std::string::npos) return "";
//    std::string ext = filepath.substr(dotPos + 1);
//    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
//    return ext;
//}
//
//// ------------------ Load MP3 File ------------------
//bool loadMP3(const std::string& filepath, std::vector<float>& samples, int& sampleRate) {
//    mp3dec_t mp3d;
//    mp3dec_file_info_t info;
//
//    if (mp3dec_load(&mp3d, filepath.c_str(), &info, NULL, NULL)) {
//        return false;
//    }
//
//    sampleRate = info.hz;
//    size_t monoSamples = info.samples / info.channels;
//    samples.resize(monoSamples);
//
//    for (size_t i = 0; i < monoSamples; ++i) {
//        float sum = 0.0f;
//        for (int ch = 0; ch < info.channels; ++ch) {
//            sum += info.buffer[i * info.channels + ch];
//        }
//        samples[i] = (sum / info.channels) / 32768.0f;
//    }
//
//    free(info.buffer);
//    return true;
//}
//
//// ------------------ Load Audio File ------------------
//bool loadAudioFile(const std::string& filepath, std::vector<float>& audioData, int& sampleRate) {
//    std::string ext = getFileExtension(filepath);
//
//    if (ext == "mp3") {
//        return loadMP3(filepath, audioData, sampleRate);
//    }
//    else if (ext == "wav") {
//        drwav wav;
//        if (!drwav_init_file(&wav, filepath.c_str(), NULL)) {
//            return false;
//        }
//
//        sampleRate = wav.sampleRate;
//        drwav_uint64 totalSamples = wav.totalPCMFrameCount * wav.channels;
//        std::vector<float> tempBuffer(totalSamples);
//        drwav_read_pcm_frames_f32(&wav, wav.totalPCMFrameCount, tempBuffer.data());
//
//        if (wav.channels == 2) {
//            audioData.resize(wav.totalPCMFrameCount);
//            for (size_t i = 0; i < wav.totalPCMFrameCount; ++i) {
//                audioData[i] = (tempBuffer[i * 2] + tempBuffer[i * 2 + 1]) / 2.0f;
//            }
//        }
//        else {
//            audioData = tempBuffer;
//        }
//
//        drwav_uninit(&wav);
//        return true;
//    }
//
//    return false;
//}
//
//// ------------------ FFT Analysis ------------------
//void simpleFFT(const std::vector<float>& signal, std::vector<double>& magnitudes, int numFreqs) {
//    int N = signal.size();
//    magnitudes.resize(numFreqs, 0.0);
//
//    for (int k = 0; k < numFreqs; ++k) {
//        double real = 0.0;
//        double imag = 0.0;
//        double freq = MIN_FREQ + (k / (double)numFreqs) * (MAX_FREQ - MIN_FREQ);
//
//        for (int n = 0; n < N; ++n) {
//            double angle = -2.0 * CV_PI * freq * n / SAMPLE_RATE;
//            real += signal[n] * cos(angle);
//            imag += signal[n] * sin(angle);
//        }
//
//        magnitudes[k] = sqrt(real * real + imag * imag) / N;
//    }
//}
//
//// ------------------ Decode to Image ------------------
//cv::Mat decodeAudioToImage(const std::vector<float>& audioData, cv::Mat& progressGui) {
//    int samplesPerCol = static_cast<int>(SAMPLE_RATE * DURATION_PER_PIXEL_COL);
//    int numCols = audioData.size() / samplesPerCol;
//
//    if (numCols <= 0) {
//        return cv::Mat();
//    }
//
//    cv::Mat decodedImage = cv::Mat::zeros(IMAGE_HEIGHT, numCols, CV_8UC1);
//
//    for (int col = 0; col < numCols; ++col) {
//        progressGui.setTo(cv::Scalar(0, 0, 0));
//        cv::putText(progressGui, "DECODING TO IMAGE...", cv::Point(150, 50),
//            cv::FONT_HERSHEY_SIMPLEX, 1, cv::Scalar(0, 255, 255), 2);
//
//        double progress = (col / (double)numCols);
//        int barWidth = static_cast<int>(progress * 600);
//        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(50 + barWidth, 150), cv::Scalar(0, 255, 0), cv::FILLED);
//        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(650, 150), cv::Scalar(255, 255, 255), 2);
//        cv::putText(progressGui, std::to_string(int(progress * 100)) + " %", cv::Point(280, 180),
//            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);
//
//        cv::imshow("Decoding Progress", progressGui);
//        cv::waitKey(1);
//
//        int startIdx = col * samplesPerCol;
//        int endIdx = std::min(startIdx + samplesPerCol, (int)audioData.size());
//        std::vector<float> segment(audioData.begin() + startIdx, audioData.begin() + endIdx);
//
//        std::vector<double> magnitudes;
//        simpleFFT(segment, magnitudes, IMAGE_HEIGHT);
//
//        for (int row = 0; row < IMAGE_HEIGHT; ++row) {
//            double intensity = magnitudes[row] * 50000.0;
//            intensity = std::min(intensity, 255.0);
//            decodedImage.at<uchar>(row, col) = static_cast<uchar>(intensity);
//        }
//    }
//
//    return decodedImage;
//}
//
//// ------------------ Reconstruct Audio from Spectrogram ------------------
//std::vector<float> reconstructAudioFromSpectrogram(const cv::Mat& spectrogram, cv::Mat& progressGui) {
//    int numCols = spectrogram.cols;
//    int numRows = spectrogram.rows;
//
//    int samplesPerCol = static_cast<int>(SAMPLE_RATE * DURATION_PER_PIXEL_COL);
//    std::vector<float> reconstructedAudio(numCols * samplesPerCol, 0.0f);
//
//    for (int col = 0; col < numCols; ++col) {
//        progressGui.setTo(cv::Scalar(0, 0, 0));
//        cv::putText(progressGui, "RECONSTRUCTING AUDIO...", cv::Point(120, 50),
//            cv::FONT_HERSHEY_SIMPLEX, 1, cv::Scalar(255, 0, 255), 2);
//
//        double progress = (col / (double)numCols);
//        int barWidth = static_cast<int>(progress * 600);
//        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(50 + barWidth, 150), cv::Scalar(255, 0, 255), cv::FILLED);
//        cv::rectangle(progressGui, cv::Point(50, 120), cv::Point(650, 150), cv::Scalar(255, 255, 255), 2);
//        cv::putText(progressGui, std::to_string(int(progress * 100)) + " %", cv::Point(280, 180),
//            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);
//
//        cv::imshow("Reconstruction Progress", progressGui);
//        cv::waitKey(1);
//
//        size_t startSample = col * samplesPerCol;
//
//        for (int row = 0; row < numRows; ++row) {
//            uchar pixelValue = spectrogram.at<uchar>(row, col);
//
//            if (pixelValue > 10) {
//                double frequency = MIN_FREQ + (row / (double)numRows) * (MAX_FREQ - MIN_FREQ);
//                double amplitude = (pixelValue / 255.0) * 0.003;
//
//                // Generate tone
//                double angleStep = (2.0 * CV_PI * frequency) / SAMPLE_RATE;
//                double currentAngle = 0.0;
//
//                for (int i = 0; i < samplesPerCol && (startSample + i) < reconstructedAudio.size(); ++i) {
//                    reconstructedAudio[startSample + i] += amplitude * sin(currentAngle);
//                    currentAngle += angleStep;
//                }
//            }
//        }
//    }
//
//    return reconstructedAudio;
//}
//
//// ------------------ Content Type Detection ------------------
//enum ContentType { UNKNOWN, TEXT, IMAGE, AUDIO_SPECTROGRAM };
//
//ContentType detectContentType(const cv::Mat& image) {
//    cv::Mat binary;
//    cv::threshold(image, binary, 30, 255, cv::THRESH_BINARY);
//
//    int whitePixels = cv::countNonZero(binary);
//    double fillRatio = whitePixels / (double)(binary.rows * binary.cols);
//
//    // Text detection
//    if (fillRatio > 0.01 && fillRatio < 0.3) {
//        return TEXT;
//    }
//
//    // Audio spectrogram detection (high vertical variance)
//    std::vector<double> rowMeans;
//    for (int row = 0; row < binary.rows; ++row) {
//        double mean = cv::mean(binary.row(row))[0];
//        rowMeans.push_back(mean);
//    }
//
//    double sum = 0.0;
//    for (double val : rowMeans) sum += val;
//    double mean = sum / rowMeans.size();
//
//    double variance = 0.0;
//    for (double val : rowMeans) {
//        variance += (val - mean) * (val - mean);
//    }
//    variance /= rowMeans.size();
//
//    if (variance > 500.0) {
//        return AUDIO_SPECTROGRAM;
//    }
//
//    return IMAGE;
//}
//
//// ------------------ Save Audio ------------------
//bool saveWAV(const std::string& filepath, const std::vector<float>& audioData, int sampleRate) {
//    drwav_data_format format;
//    format.container = drwav_container_riff;
//    format.format = DR_WAVE_FORMAT_IEEE_FLOAT;
//    format.channels = 1;
//    format.sampleRate = sampleRate;
//    format.bitsPerSample = 32;
//
//    drwav wav;
//    if (drwav_init_file_write(&wav, filepath.c_str(), &format, NULL)) {
//        drwav_write_pcm_frames(&wav, audioData.size(), audioData.data());
//        drwav_uninit(&wav);
//        return true;
//    }
//    return false;
//}
//
//// ------------------ Main ------------------
//int main() {
//    cv::Mat gui = cv::Mat::zeros(700, 900, CV_8UC3);
//
//    while (true) {
//        gui.setTo(cv::Scalar(20, 20, 20));
//        cv::rectangle(gui, cv::Point(20, 20), cv::Point(880, 520), cv::Scalar(255, 0, 255), 3);
//
//        cv::putText(gui, "GHOST SOUND ADVANCED DECODER", cv::Point(140, 80),
//            cv::FONT_HERSHEY_SIMPLEX, 1.3, cv::Scalar(255, 0, 255), 3);
//
//        cv::putText(gui, "SELECT DECODING MODE:", cv::Point(50, 160),
//            cv::FONT_HERSHEY_SIMPLEX, 0.9, cv::Scalar(0, 255, 255), 2);
//
//        cv::putText(gui, "[1] : DECODE TO IMAGE", cv::Point(80, 230),
//            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);
//        cv::putText(gui, "      (Extract images/text from encoded audio)", cv::Point(80, 260),
//            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(150, 150, 150), 1);
//
//        cv::putText(gui, "[2] : DECODE TO AUDIO", cv::Point(80, 330),
//            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 255, 255), 2);
//        cv::putText(gui, "      (Reconstruct original audio from encoded file)", cv::Point(80, 360),
//            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(150, 150, 150), 1);
//
//        cv::putText(gui, "[ESC] : EXIT", cv::Point(80, 430),
//            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(255, 100, 100), 2);
//
//        cv::putText(gui, "Supports: WAV & MP3 | Auto-detects content type", cv::Point(180, 490),
//            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(100, 100, 100), 1);
//
//        cv::imshow("GHOST Sound ADVANCED DECODER", gui);
//        char choice = cv::waitKey(0);
//
//        if (choice == 27) break;
//
//        // ------------------ MODE 1: Decode to Image ------------------
//        if (choice == '1') {
//            std::string audioPath = openFileDialog();
//            if (audioPath.empty()) continue;
//
//            std::vector<float> audioData;
//            int sampleRate;
//
//            if (!loadAudioFile(audioPath, audioData, sampleRate)) {
//                MessageBoxA(NULL, "Failed to load audio file!", "ERROR", MB_ICONERROR);
//                continue;
//            }
//
//            cv::Mat progressGui(200, 700, CV_8UC3);
//            cv::Mat decodedImage = decodeAudioToImage(audioData, progressGui);
//            cv::destroyWindow("Decoding Progress");
//
//            if (decodedImage.empty()) continue;
//
//            cv::Mat enhanced;
//            decodedImage.convertTo(enhanced, -1, 1.5, 0);
//            cv::GaussianBlur(enhanced, enhanced, cv::Size(3, 3), 0.5);
//
//            ContentType contentType = detectContentType(enhanced);
//            std::string typeStr = (contentType == TEXT) ? "TEXT" :
//                (contentType == AUDIO_SPECTROGRAM) ? "AUDIO SPECTROGRAM" :
//                (contentType == IMAGE) ? "IMAGE" : "UNKNOWN";
//
//            std::string msg = "Content detected: " + typeStr + "\n\n";
//            if (contentType == TEXT) {
//                msg += "Use OCR software to extract text.";
//            }
//            else if (contentType == AUDIO_SPECTROGRAM) {
//                msg += "This appears to be an encoded audio file.\nUse MODE 2 to reconstruct the original audio.";
//            }
//            MessageBoxA(NULL, msg.c_str(), "CONTENT DETECTION", MB_ICONINFORMATION);
//
//            cv::Mat display;
//            cv::resize(enhanced, display, cv::Size(), 2.0, 2.0, cv::INTER_NEAREST);
//
//            cv::namedWindow("DECODED IMAGE - Press 'S' to Save", cv::WINDOW_NORMAL);
//            cv::imshow("DECODED IMAGE - Press 'S' to Save", display);
//
//            while (true) {
//                int key = cv::waitKey(0);
//                if (key == 27) {
//                    cv::destroyWindow("DECODED IMAGE - Press 'S' to Save");
//                    break;
//                }
//                if (key == 's' || key == 'S') {
//                    std::string savePath = saveImageDialog();
//                    if (!savePath.empty()) {
//                        if (cv::imwrite(savePath, enhanced)) {
//                            MessageBoxA(NULL, ("Image saved to:\n" + savePath).c_str(), "SUCCESS", MB_ICONINFORMATION);
//                        }
//                    }
//                }
//            }
//        }
//
//        // ------------------ MODE 2: Decode to Audio ------------------
//        else if (choice == '2') {
//            std::string audioPath = openFileDialog();
//            if (audioPath.empty()) continue;
//
//            std::vector<float> audioData;
//            int sampleRate;
//
//            if (!loadAudioFile(audioPath, audioData, sampleRate)) {
//                MessageBoxA(NULL, "Failed to load audio file!", "ERROR", MB_ICONERROR);
//                continue;
//            }
//
//            // First decode to image
//            cv::Mat progressGui(200, 700, CV_8UC3);
//            cv::Mat spectrogram = decodeAudioToImage(audioData, progressGui);
//
//            if (spectrogram.empty()) continue;
//
//            cv::Mat enhanced;
//            spectrogram.convertTo(enhanced, -1, 1.5, 0);
//
//            // Check if it's actually audio content
//            ContentType contentType = detectContentType(enhanced);
//            if (contentType != AUDIO_SPECTROGRAM) {
//                std::string msg = "Warning: This file doesn't appear to contain encoded audio.\n";
//                msg += "Detected content type: " + std::string((contentType == TEXT) ? "TEXT" : "IMAGE");
//                msg += "\n\nContinue anyway?";
//
//                int result = MessageBoxA(NULL, msg.c_str(), "WARNING", MB_YESNO | MB_ICONWARNING);
//                if (result == IDNO) continue;
//            }
//
//            // Reconstruct audio
//            std::vector<float> reconstructedAudio = reconstructAudioFromSpectrogram(enhanced, progressGui);
//            cv::destroyWindow("Reconstruction Progress");
//
//            if (reconstructedAudio.empty()) {
//                MessageBoxA(NULL, "Failed to reconstruct audio!", "ERROR", MB_ICONERROR);
//                continue;
//            }
//
//            // Save reconstructed audio
//            std::string savePath = saveAudioDialog();
//            if (!savePath.empty()) {
//                if (saveWAV(savePath, reconstructedAudio, SAMPLE_RATE)) {
//                    std::string msg = "Audio reconstructed successfully!\n\n";
//                    msg += "Saved to: " + savePath + "\n";
//                    msg += "Sample Rate: " + std::to_string(SAMPLE_RATE) + " Hz\n";
//                    msg += "Duration: " + std::to_string(reconstructedAudio.size() / SAMPLE_RATE) + " seconds\n";
//                    msg += "Samples: " + std::to_string(reconstructedAudio.size());
//
//                    MessageBoxA(NULL, msg.c_str(), "SUCCESS", MB_ICONINFORMATION);
//                }
//                else {
//                    MessageBoxA(NULL, "Failed to save audio file!", "ERROR", MB_ICONERROR);
//                }
//            }
//        }
//    }
//
//    cv::destroyAllWindows();
//    return 0;
//}