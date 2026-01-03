#include <QApplication>
#include <QMainWindow>
#include <QSerialPort>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QDebug>
#include <QTime>
#include <QScrollBar>
#include <QDateTime>
#include <QPainter>
#include <QVector>
#include <QPushButton>
#include <QGroupBox>
#include <QtMath>
#include <algorithm>

// Bộ lọc trung bình động
class MovingAverageFilter {
public:
    MovingAverageFilter(int windowSize = 3) : windowSize(windowSize) {}
    
    double filter(double newValue) {
        buffer.append(newValue);
        if (buffer.size() > windowSize) {
            buffer.removeFirst();
        }
        double sum = 0;
        for (double val : buffer) {
            sum += val;
        }
        return sum / buffer.size();
    }
    
    void clear() {
        buffer.clear();
    }

private:
    QVector<double> buffer;
    int windowSize;
};

// Bộ lọc Median
class MedianFilter {
public:
    MedianFilter(int windowSize = 4) : windowSize(windowSize) {}
    
    double filter(double newValue) {
        buffer.append(newValue);
        if (buffer.size() > windowSize) {
            buffer.removeFirst();
        }
        QVector<double> sorted = buffer;
        std::sort(sorted.begin(), sorted.end());
        int mid = sorted.size() / 2;
        if (sorted.size() % 2 == 0) {
            return (sorted[mid-1] + sorted[mid]) / 2.0;
        } else {
            return sorted[mid];
        }
    }
    
    void clear() {
        buffer.clear();
    }

private:
    QVector<double> buffer;
    int windowSize;
};

// Cấu trúc lưu thông tin ECG
struct ECGMetrics {
    // Nhịp tim
    double heartRate = 0;           // BPM
    int peakCount = 0;              // Số đỉnh R
    
    // Khoảng RR
    double rrInterval = 0;          // Khoảng RR trung bình (ms)
    double rrMin = 0;               // RR ngắn nhất
    double rrMax = 0;               // RR dài nhất
    QVector<double> rrIntervals;    // Danh sách các khoảng RR
    
    // HRV (Heart Rate Variability)
    double sdnn = 0;                // Độ lệch chuẩn RR intervals
    double rmssd = 0;               // Root mean square of successive differences
    double pnn50 = 0;               // % các RR khác biệt > 50ms
    
    // Trạng thái
    bool hasValidData = false;
    QString diagnosis;
};

// Widget vẽ biểu đồ với phân tích ECG
class ECGChartWidget : public QWidget {
public:
    ECGChartWidget(QWidget *parent = nullptr) : QWidget(parent) {
        setMinimumSize(600, 300);
        maxDataPoints = 1000;
        
        medianFilter = new MedianFilter(4);
        movingAvgFilter = new MovingAverageFilter(3);
        
        // Tham số phát hiện đỉnh R
        adaptiveThreshold = true;
        thresholdMultiplier = 0.6;  // 60% của max
        minPeakDistance = 200;      // Tối thiểu 200ms giữa các đỉnh (300 BPM max)
        lastPeakTime = 0;
    }
    
    void addDataPoint(double value, qint64 timestamp) {
        rawDataPoints.append(value);
        timeStamps.append(timestamp);
        
        // Lọc nhiễu
        double filtered = medianFilter->filter(value);
        filtered = movingAvgFilter->filter(filtered);
        filteredDataPoints.append(filtered);
        
        if (rawDataPoints.size() > maxDataPoints) {
            rawDataPoints.removeFirst();
            timeStamps.removeFirst();
            filteredDataPoints.removeFirst();
        }
        
        // Cập nhật ngưỡng tự động
        updateAdaptiveThreshold();
        
        // Phát hiện đỉnh R
        detectRPeak();
        
        // Tính toán các chỉ số ECG
        calculateECGMetrics();
        
        updateMinMax();
        update();
    }
    
    void clearData() {
        rawDataPoints.clear();
        timeStamps.clear();
        filteredDataPoints.clear();
        rPeaks.clear();
        medianFilter->clear();
        movingAvgFilter->clear();
        metrics = ECGMetrics();
        baselineValue = 0;
        lastPeakTime = 0;
        update();
    }
    
    ECGMetrics getMetrics() const {
        return metrics;
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        
        int w = width();
        int h = height();
        
        painter.fillRect(rect(), Qt::white);
        painter.setPen(QPen(Qt::black, 2));
        painter.drawRect(1, 1, w-2, h-2);
        
        if (filteredDataPoints.isEmpty()) {
            painter.drawText(rect(), Qt::AlignCenter, "Đang chờ dữ liệu ECG...");
            return;
        }
        
        // Vẽ lưới
        painter.setPen(QPen(QColor(240, 240, 240), 1));
        for (int i = 1; i < 10; ++i) {
            int y = h * i / 10;
            painter.drawLine(0, y, w, y);
        }
        for (int i = 1; i < 10; ++i) {
            int x = w * i / 10;
            painter.drawLine(x, 0, x, h);
        }
        
        int margin = 50;
        
        // Vẽ trục
        painter.setPen(QPen(Qt::black, 2));
        painter.drawLine(margin, 10, margin, h - 30);
        painter.drawLine(margin, h - 30, w - 10, h - 30);
        
        // Vẽ nhãn trục Y
        painter.setFont(QFont("Arial", 9));
        for (int i = 0; i <= 5; ++i) {
            int y = h - 30 - (h - 40) * i / 5;
            double value = minValue + (maxValue - minValue) * i / 5;
            painter.drawText(5, y + 5, QString::number(value, 'f', 0));
            painter.drawLine(margin - 5, y, margin, y);
        }
        
        // Vẽ ngưỡng phát hiện
        if (maxValue > minValue && baselineValue > 0) {
            double yScale = (double)(h - 40) / (maxValue - minValue);
            double threshold = baselineValue * thresholdMultiplier;
            int thresholdY = h - 30 - (threshold - minValue) * yScale;
            painter.setPen(QPen(QColor(255, 100, 100), 1, Qt::DashLine));
            painter.drawLine(margin, thresholdY, w - 10, thresholdY);
        }
        
        // Vẽ đường ECG
        if (filteredDataPoints.size() > 1) {
            painter.setPen(QPen(QColor(0, 100, 255), 2));
            
            double xScale = (double)(w - margin - 10) / (filteredDataPoints.size() - 1);
            double yScale = (double)(h - 40) / (maxValue - minValue);
            
            for (int i = 1; i < filteredDataPoints.size(); ++i) {
                double x1 = margin + (i - 1) * xScale;
                double y1 = h - 30 - (filteredDataPoints[i-1] - minValue) * yScale;
                double x2 = margin + i * xScale;
                double y2 = h - 30 - (filteredDataPoints[i] - minValue) * yScale;
                
                painter.drawLine(QPointF(x1, y1), QPointF(x2, y2));
            }
            
            // Đánh dấu đỉnh R
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(255, 0, 0));
            for (int peakIdx : rPeaks) {
                if (peakIdx >= 0 && peakIdx < filteredDataPoints.size()) {
                    double x = margin + peakIdx * xScale;
                    double y = h - 30 - (filteredDataPoints[peakIdx] - minValue) * yScale;
                    painter.drawEllipse(QPointF(x, y), 5, 5);
                    
                    painter.setPen(QColor(255, 0, 0));
                    painter.setFont(QFont("Arial", 10, QFont::Bold));
                    painter.drawText(x - 8, y - 10, "R");
                    painter.setPen(Qt::NoPen);
                }
            }
        }
        
        // Thông tin tổng quan
        painter.setPen(Qt::black);
        painter.setFont(QFont("Arial", 10, QFont::Bold));
        QString info = QString("Samples: %1 | Peaks: %2 | HR: %3 BPM")
            .arg(filteredDataPoints.size())
            .arg(metrics.peakCount)
            .arg(metrics.heartRate, 0, 'f', 1);
        painter.drawText(margin, 20, info);
    }

private:
    QVector<double> rawDataPoints;
    QVector<qint64> timeStamps;
    QVector<double> filteredDataPoints;
    QVector<int> rPeaks;
    int maxDataPoints;
    double minValue = 0;
    double maxValue = 4095;
    
    MovingAverageFilter *movingAvgFilter;
    MedianFilter *medianFilter;
    
    ECGMetrics metrics;
    
    // Tham số phát hiện đỉnh
    bool adaptiveThreshold;
    double baselineValue;
    double thresholdMultiplier;
    int minPeakDistance;
    qint64 lastPeakTime;
    
    void updateMinMax() {
        if (filteredDataPoints.isEmpty()) return;
        
        minValue = *std::min_element(filteredDataPoints.begin(), filteredDataPoints.end());
        maxValue = *std::max_element(filteredDataPoints.begin(), filteredDataPoints.end());
        
        double range = maxValue - minValue;
        if (range < 1) range = 100;
        minValue -= range * 0.1;
        maxValue += range * 0.1;
    }
    
    void updateAdaptiveThreshold() {
        if (filteredDataPoints.size() < 20) return;
        
        // Lấy max trong cửa sổ gần nhất
        int start = qMax(0, filteredDataPoints.size() - 100);
        double localMax = 0;
        for (int i = start; i < filteredDataPoints.size(); ++i) {
            if (filteredDataPoints[i] > localMax) {
                localMax = filteredDataPoints[i];
            }
        }
        
        baselineValue = localMax;
    }
    
    void detectRPeak() {
        if (filteredDataPoints.size() < 3) return;
        
        int i = filteredDataPoints.size() - 2;
        
        // Kiểm tra đỉnh
        if (filteredDataPoints[i] > filteredDataPoints[i-1] && 
            filteredDataPoints[i] > filteredDataPoints[i+1]) {
            
            double threshold = baselineValue * thresholdMultiplier;
            
            if (filteredDataPoints[i] > threshold) {
                qint64 currentTime = timeStamps[i];
                
                // Kiểm tra khoảng cách thời gian
                if (lastPeakTime == 0 || (currentTime - lastPeakTime) >= minPeakDistance) {
                    
                    // Kiểm tra khoảng cách mẫu
                    if (rPeaks.isEmpty() || (i - rPeaks.last()) >= 15) {
                        rPeaks.append(i);
                        lastPeakTime = currentTime;
                        
                        qDebug() << "🔴 Phát hiện đỉnh R:" << rPeaks.size() 
                                 << "tại" << i 
                                 << "value:" << filteredDataPoints[i]
                                 << "time:" << currentTime << "ms";
                    }
                }
            }
        }
        
        // Giữ các đỉnh trong cửa sổ
        while (!rPeaks.isEmpty() && rPeaks.first() < filteredDataPoints.size() - maxDataPoints) {
            rPeaks.removeFirst();
        }
    }
    
    void calculateECGMetrics() {
        metrics.peakCount = rPeaks.size();
        
        if (rPeaks.size() < 2) {
            metrics.hasValidData = false;
            return;
        }
        
        // Tính khoảng RR
        metrics.rrIntervals.clear();
        
        for (int i = 1; i < rPeaks.size(); ++i) {
            int idx1 = rPeaks[i-1];
            int idx2 = rPeaks[i];
            
            if (idx1 < timeStamps.size() && idx2 < timeStamps.size()) {
                double rr = timeStamps[idx2] - timeStamps[idx1];
                
                // Lọc RR hợp lý (300-2000ms tương ứng 30-200 BPM)
                if (rr >= 300 && rr <= 2000) {
                    metrics.rrIntervals.append(rr);
                }
            }
        }
        
        if (metrics.rrIntervals.isEmpty()) {
            metrics.hasValidData = false;
            return;
        }
        
        // RR trung bình
        double sum = 0;
        metrics.rrMin = metrics.rrIntervals.first();
        metrics.rrMax = metrics.rrIntervals.first();
        
        for (double rr : metrics.rrIntervals) {
            sum += rr;
            if (rr < metrics.rrMin) metrics.rrMin = rr;
            if (rr > metrics.rrMax) metrics.rrMax = rr;
        }
        
        metrics.rrInterval = sum / metrics.rrIntervals.size();
        
        // Heart Rate (BPM)
        if (metrics.rrInterval > 0) {
            metrics.heartRate = 60000.0 / metrics.rrInterval;
        }
        
        // SDNN (Standard Deviation of NN intervals)
        if (metrics.rrIntervals.size() > 1) {
            double mean = metrics.rrInterval;
            double variance = 0;
            for (double rr : metrics.rrIntervals) {
                variance += qPow(rr - mean, 2);
            }
            variance /= metrics.rrIntervals.size();
            metrics.sdnn = qSqrt(variance);
        }
        
        // RMSSD (Root Mean Square of Successive Differences)
        if (metrics.rrIntervals.size() > 1) {
            double sumSquaredDiff = 0;
            for (int i = 1; i < metrics.rrIntervals.size(); ++i) {
                double diff = metrics.rrIntervals[i] - metrics.rrIntervals[i-1];
                sumSquaredDiff += diff * diff;
            }
            metrics.rmssd = qSqrt(sumSquaredDiff / (metrics.rrIntervals.size() - 1));
        }
        
        // pNN50 (% of successive RR differences > 50ms)
        if (metrics.rrIntervals.size() > 1) {
            int count50 = 0;
            for (int i = 1; i < metrics.rrIntervals.size(); ++i) {
                if (qAbs(metrics.rrIntervals[i] - metrics.rrIntervals[i-1]) > 50) {
                    count50++;
                }
            }
            metrics.pnn50 = 100.0 * count50 / (metrics.rrIntervals.size() - 1);
        }
        
        // Chẩn đoán
        makeDiagnosis();
        
        metrics.hasValidData = true;
    }
    
    void makeDiagnosis() {
        QString diagnosis;
        
        // Phân loại nhịp tim
        if (metrics.heartRate < 60) {
            diagnosis = "⚠️ Nhịp chậm (Bradycardia)";
        } else if (metrics.heartRate > 100) {
            diagnosis = "⚠️ Nhịp nhanh (Tachycardia)";
        } else {
            diagnosis = "✅ Nhịp bình thường (Normal Sinus Rhythm)";
        }
        
        // Đánh giá đều/không đều
        if (metrics.sdnn > 50) {
            diagnosis += " | Nhịp không đều";
        } else {
            diagnosis += " | Nhịp đều";
        }
        
        // Đánh giá HRV
        if (metrics.sdnn < 20) {
            diagnosis += " | HRV thấp (stress/mệt mỏi)";
        } else if (metrics.sdnn > 100) {
            diagnosis += " | HRV cao (sức khỏe tốt)";
        }
        
        metrics.diagnosis = diagnosis;
    }
};

class MainWindow : public QMainWindow {
public:
    MainWindow() {
        QWidget *centralWidget = new QWidget(this);
        QVBoxLayout *mainLayout = new QVBoxLayout(centralWidget);
        
        // Tiêu đề
        QLabel *titleLabel = new QLabel("❤️ ESP32 ECG Monitor - Phân tích toàn diện", this);
        titleLabel->setStyleSheet("font-size: 18px; font-weight: bold; padding: 10px; background: #2196F3; color: white;");
        titleLabel->setAlignment(Qt::AlignCenter);
        mainLayout->addWidget(titleLabel);
        
        // Biểu đồ
        chartWidget = new ECGChartWidget(this);
        mainLayout->addWidget(chartWidget, 3);
        
        // Panel chỉ số ECG
        QHBoxLayout *metricsLayout = new QHBoxLayout();
        
        // Nhịp tim
        QGroupBox *hrBox = new QGroupBox("💓 Nhịp tim", this);
        QVBoxLayout *hrLayout = new QVBoxLayout(hrBox);
        hrLabel = new QLabel("--- BPM", this);
        hrLabel->setStyleSheet("font-size: 32px; font-weight: bold; color: #E91E63;");
        hrLabel->setAlignment(Qt::AlignCenter);
        hrLayout->addWidget(hrLabel);
        peakLabel = new QLabel("Đỉnh R: 0", this);
        peakLabel->setAlignment(Qt::AlignCenter);
        hrLayout->addWidget(peakLabel);
        metricsLayout->addWidget(hrBox);
        
        // Khoảng RR
        QGroupBox *rrBox = new QGroupBox("📏 Khoảng RR", this);
        QVBoxLayout *rrLayout = new QVBoxLayout(rrBox);
        rrAvgLabel = new QLabel("TB: --- ms", this);
        rrAvgLabel->setStyleSheet("font-size: 16px; font-weight: bold;");
        rrLayout->addWidget(rrAvgLabel);
        rrMinLabel = new QLabel("Min: ---", this);
        rrLayout->addWidget(rrMinLabel);
        rrMaxLabel = new QLabel("Max: ---", this);
        rrLayout->addWidget(rrMaxLabel);
        metricsLayout->addWidget(rrBox);
        
        // HRV
        QGroupBox *hrvBox = new QGroupBox("📊 HRV (Biến thiên nhịp)", this);
        QVBoxLayout *hrvLayout = new QVBoxLayout(hrvBox);
        sdnnLabel = new QLabel("SDNN: --- ms", this);
        sdnnLabel->setStyleSheet("font-weight: bold;");
        hrvLayout->addWidget(sdnnLabel);
        rmssdLabel = new QLabel("RMSSD: --- ms", this);
        hrvLayout->addWidget(rmssdLabel);
        pnn50Label = new QLabel("pNN50: --- %", this);
        hrvLayout->addWidget(pnn50Label);
        metricsLayout->addWidget(hrvBox);
        
        mainLayout->addLayout(metricsLayout);
        
        // Chẩn đoán
        QGroupBox *diagBox = new QGroupBox("🩺 Đánh giá", this);
        QVBoxLayout *diagLayout = new QVBoxLayout(diagBox);
        diagnosisLabel = new QLabel("Đang phân tích...", this);
        diagnosisLabel->setWordWrap(true);
        diagnosisLabel->setStyleSheet("font-size: 13px; padding: 10px; background: #E0E0E0;");
        diagLayout->addWidget(diagnosisLabel);
        mainLayout->addWidget(diagBox);
        
        // Thông tin và điều khiển
        QHBoxLayout *controlLayout = new QHBoxLayout();
        
        statusLabel = new QLabel("Đang kết nối...", this);
        statusLabel->setStyleSheet("padding: 8px; color: blue; font-weight: bold;");
        controlLayout->addWidget(statusLabel, 2);
        
        currentValueLabel = new QLabel("Giá trị: ---", this);
        currentValueLabel->setStyleSheet("font-size: 14px; padding: 8px; color: green;");
        controlLayout->addWidget(currentValueLabel, 1);
        
        QPushButton *clearButton = new QPushButton("🗑️ Đo lại", this);
        clearButton->setStyleSheet("padding: 10px; font-size: 14px; background: #f44336; color: white; font-weight: bold;");
        connect(clearButton, &QPushButton::clicked, this, &MainWindow::clearAll);
        controlLayout->addWidget(clearButton);
        
        mainLayout->addLayout(controlLayout);
        
        setCentralWidget(centralWidget);
        setWindowTitle("ESP32 ECG Analysis System");
        resize(1100, 850);
        
        // Serial Port
        serial = new QSerialPort(this);
        serial->setPortName("/dev/ttyUSB0");
        serial->setBaudRate(QSerialPort::Baud115200);
        
        if (serial->open(QIODevice::ReadOnly)) {
            statusLabel->setText("✅ Kết nối thành công");
            statusLabel->setStyleSheet("padding: 8px; color: green; font-weight: bold;");
            connect(serial, &QSerialPort::readyRead, this, &MainWindow::readData);
        } else {
            statusLabel->setText("❌ Lỗi kết nối");
            statusLabel->setStyleSheet("padding: 8px; color: red; font-weight: bold;");
        }
        
        startTime = QDateTime::currentMSecsSinceEpoch();
    }

private:
    QSerialPort *serial;
    QLabel *statusLabel, *currentValueLabel;
    QLabel *hrLabel, *peakLabel;
    QLabel *rrAvgLabel, *rrMinLabel, *rrMaxLabel;
    QLabel *sdnnLabel, *rmssdLabel, *pnn50Label;
    QLabel *diagnosisLabel;
    ECGChartWidget *chartWidget;
    qint64 startTime;
    
    void readData() {
        while (serial->canReadLine()) {
            QByteArray line = serial->readLine().trimmed();
            
            bool ok;
            double value = line.toDouble(&ok);
            
            if (ok) {
                qint64 timestamp = QDateTime::currentMSecsSinceEpoch() - startTime;
                chartWidget->addDataPoint(value, timestamp);
                
                currentValueLabel->setText(QString("Giá trị: %1").arg(value, 0, 'f', 2));
                
                updateMetrics();
            }
        }
    }
    
    void updateMetrics() {
        ECGMetrics metrics = chartWidget->getMetrics();
        
        // Cập nhật nhịp tim
        if (metrics.hasValidData) {
            hrLabel->setText(QString("%1 BPM").arg(metrics.heartRate, 0, 'f', 1));
            hrLabel->setStyleSheet("font-size: 32px; font-weight: bold; color: #E91E63;");
        } else {
            hrLabel->setText("--- BPM");
            hrLabel->setStyleSheet("font-size: 32px; font-weight: bold; color: #999;");
        }
        
        peakLabel->setText(QString("Đỉnh R: %1").arg(metrics.peakCount));
        
        // Cập nhật RR
        if (metrics.hasValidData) {
            rrAvgLabel->setText(QString("TB: %1 ms").arg(metrics.rrInterval, 0, 'f', 1));
            rrMinLabel->setText(QString("Min: %1 ms").arg(metrics.rrMin, 0, 'f', 1));
            rrMaxLabel->setText(QString("Max: %1 ms").arg(metrics.rrMax, 0, 'f', 1));
        } else {
            rrAvgLabel->setText("TB: ---");
            rrMinLabel->setText("Min: ---");
            rrMaxLabel->setText("Max: ---");
        }
        
        // Cập nhật HRV
        if (metrics.hasValidData) {
            sdnnLabel->setText(QString("SDNN: %1 ms").arg(metrics.sdnn, 0, 'f', 1));
            rmssdLabel->setText(QString("RMSSD: %1 ms").arg(metrics.rmssd, 0, 'f', 1));
            pnn50Label->setText(QString("pNN50: %1 %").arg(metrics.pnn50, 0, 'f', 1));
        } else {
            sdnnLabel->setText("SDNN: ---");
            rmssdLabel->setText("RMSSD: ---");
            pnn50Label->setText("pNN50: ---");
        }
        
        // Cập nhật chẩn đoán
        if (metrics.hasValidData) {
            diagnosisLabel->setText(metrics.diagnosis);
            
            if (metrics.heartRate >= 60 && metrics.heartRate <= 100) {
                diagnosisLabel->setStyleSheet("font-size: 13px; padding: 10px; background: #C8E6C9; color: #1B5E20; font-weight: bold;");
            } else {
                diagnosisLabel->setStyleSheet("font-size: 13px; padding: 10px; background: #FFCCBC; color: #BF360C; font-weight: bold;");
            }
        } else {
            if (metrics.peakCount == 0) {
                diagnosisLabel->setText("⏳ Đang tìm đỉnh R đầu tiên...");
            } else if (metrics.peakCount == 1) {
                diagnosisLabel->setText("🔍 Đã có 1 đỉnh R - Chờ đỉnh tiếp theo...");
            } else {
                diagnosisLabel->setText("⚙️ Đang phân tích dữ liệu...");
            }
            diagnosisLabel->setStyleSheet("font-size: 13px; padding: 10px; background: #E0E0E0;");
        }
    }
    
    void clearAll() {
        chartWidget->clearData();
        hrLabel->setText("--- BPM");
        peakLabel->setText("Đỉnh R: 0");
        rrAvgLabel->setText("TB: ---");
        rrMinLabel->setText("Min: ---");
        rrMaxLabel->setText("Max: ---");
        sdnnLabel->setText("SDNN: ---");
        rmssdLabel->setText("RMSSD: ---");
        pnn50Label->setText("pNN50: ---");
        diagnosisLabel->setText("Đã xóa dữ liệu.");
        currentValueLabel->setText("Giá trị: ---");
        startTime = QDateTime::currentMSecsSinceEpoch();
    }
};

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    MainWindow w;
    w.show();
    return app.exec();
}
