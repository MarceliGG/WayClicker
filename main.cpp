#include "xx-hotkey-v1-client-protocol.h"

#include <QApplication>
#include <QByteArray>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QThread>
#include <QVBoxLayout>
#include <QWidget>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stop_token>
#include <thread>

#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <wayland-client.h>
#include <xkbcommon/xkbcommon-keysyms.h>

std::mutex waitMutex;
std::condition_variable_any wake;
std::jthread worker;

class HotkeyWorker final : public QThread {
  Q_OBJECT

public:
  using QThread::QThread;

signals:
  void activated();
  void registrationResult(bool accepted, const QString &message);

protected:
  void run() override {
    wl_display *display = wl_display_connect(nullptr);
    if (!display) {
      emit registrationResult(false, "Could not connect to Wayland.");
      return;
    }

    wl_registry *registry = wl_display_get_registry(display);
    if (!registry) {
      emit registrationResult(false, "Could not get Wayland registry.");
      wl_display_disconnect(display);
      return;
    }

    wl_registry_listener registry_listener = {
        .global =
            [](void *data, wl_registry *registry, uint32_t name,
               const char *interface, uint32_t version) {
              auto *self = static_cast<HotkeyWorker *>(data);

              if (std::strcmp(interface, xx_hotkey_manager_v1_interface.name) ==
                  0) {
                const uint32_t bindVersion = qMin(version, uint32_t(1));

                self->manager =
                    static_cast<xx_hotkey_manager_v1 *>(wl_registry_bind(
                        registry, name, &xx_hotkey_manager_v1_interface,
                        bindVersion));
              }
            },
        .global_remove = [](void *, wl_registry *, uint32_t) {}};

    wl_registry_add_listener(registry, &registry_listener, this);
    wl_display_roundtrip(display);

    if (!manager) {
      emit registrationResult(
          false, "Compositor does not expose xx_hotkey_manager_v1.");
      wl_registry_destroy(registry);
      wl_display_disconnect(display);
      return;
    }

    xx_hotkey_manager_v1_set_app_id(manager, "WayClicker");

    hotkey = xx_hotkey_manager_v1_create_hotkey(manager);

    static const xx_hotkey_v1_listener hotkey_listener = {
        .bound =
            [](void *data, xx_hotkey_v1 *) {
              auto *self = static_cast<HotkeyWorker *>(data);
              emit self->registrationResult(true, "Hotkey registered.");
            },
        .denied =
            [](void *data, xx_hotkey_v1 *, uint32_t, const char *message) {
              auto *self = static_cast<HotkeyWorker *>(data);
              emit self->registrationResult(
                  false, QString::fromUtf8(message ? message : ""));
              self->requestInterruption();
            },
        .revoked =
            [](void *data, xx_hotkey_v1 *, const char *message) {
              auto *self = static_cast<HotkeyWorker *>(data);
              emit self->registrationResult(
                  false, QStringLiteral("Hotkey revoked: %1")
                             .arg(QString::fromUtf8(message ? message : "")));
              xx_hotkey_v1_destroy(self->hotkey);
              self->hotkey = nullptr;
              self->requestInterruption();
            },
        .triggered =
            [](void *data, xx_hotkey_v1 *, uint32_t, uint32_t) {
              auto *self = static_cast<HotkeyWorker *>(data);
              emit self->activated();
            },
        .released = [](void *, xx_hotkey_v1 *, uint32_t, uint32_t) {},
    };

    xx_hotkey_v1_add_listener(hotkey, &hotkey_listener, this);
    xx_hotkey_v1_set_description(hotkey, "Toggle WayClicker");
    xx_hotkey_v1_set_key_trigger(hotkey, XKB_KEY_F6, 0);
    xx_hotkey_v1_commit(hotkey);

    timespec ts{0, 100'000'000}; // 100 ms
    while (!isInterruptionRequested()) {
      if (wl_display_dispatch_timeout(display, &ts) < 0)
        break;
    }

    if (hotkey)
      xx_hotkey_v1_destroy(hotkey);
    xx_hotkey_manager_v1_destroy(manager);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
  }

private:
  xx_hotkey_manager_v1 *manager = nullptr;
  xx_hotkey_v1 *hotkey = nullptr;
};

static void udev_emit(int fd, int type, int code, int value) {
  input_event ev{};
  ev.type = type;
  ev.code = code;
  ev.value = value;
  if (write(fd, &ev, sizeof(ev)) != sizeof(ev)) {
    perror("write");
    std::exit(1);
  }
}

void start_loop(int intervalMs, int durationMs, int fd) {
  worker = std::jthread([intervalMs, durationMs, fd](std::stop_token stop) {
    const auto interval = std::chrono::milliseconds(intervalMs);
    const auto duration = std::chrono::milliseconds(durationMs);

    auto next = std::chrono::steady_clock::now();
    std::unique_lock lock(waitMutex);

    while (!stop.stop_requested()) {
      next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
          interval);

      udev_emit(fd, EV_KEY, BTN_LEFT, 1);
      udev_emit(fd, EV_SYN, SYN_REPORT, 0);

      wake.wait_for(lock, stop, duration, [] { return false; });

      udev_emit(fd, EV_KEY, BTN_LEFT, 0);
      udev_emit(fd, EV_SYN, SYN_REPORT, 0);

      wake.wait_until(lock, stop, next, [] { return false; });
    }
  });
}

void show_error(QWidget *window, const char *msg) {
  perror(msg);
  QMessageBox::critical(window, "WayClicker Error", msg);
}

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);

  app.setDesktopFileName("WayClicker");

  QWidget window;
  window.setWindowTitle("WayClicker (Stopped)");

  int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
  if (fd < 0) {
    show_error(&window, "Could not open /dev/uinput");
    return 1;
  }

  if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
      ioctl(fd, UI_SET_KEYBIT, BTN_LEFT) < 0) {
    show_error(&window, "Virtual device configuration error");
    close(fd);
    return 1;
  }

  uinput_setup setup{};
  setup.id.bustype = BUS_USB;
  setup.id.vendor = 0x1234;
  setup.id.product = 0x1234;
  std::strncpy(setup.name, "WayClicker Virtual Mouse",
               UINPUT_MAX_NAME_SIZE - 1);

  if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
    show_error(&window, "Could not create virtual device");
    close(fd);
    return 1;
  }

  auto *main_layout = new QVBoxLayout(&window);

  auto *interval_row = new QWidget();
  auto *interval_layout = new QHBoxLayout(interval_row);

  auto *interval_label = new QLabel("Interval (ms):", interval_row);
  auto *interval_input = new QSpinBox(interval_row);
  interval_input->setRange(10, 60000);
  interval_input->setValue(100);

  interval_layout->addWidget(interval_label);
  interval_layout->addWidget(interval_input);
  main_layout->addWidget(interval_row);

  auto *duration_row = new QWidget();
  auto *duration_layout = new QHBoxLayout(duration_row);

  auto *duration_label = new QLabel("Duration (ms):", duration_row);
  auto *duration_input = new QSpinBox(duration_row);
  duration_input->setRange(5, 50);
  duration_input->setValue(10);

  duration_layout->addWidget(duration_label);
  duration_layout->addWidget(duration_input);
  main_layout->addWidget(duration_row);

  QObject::connect(
      interval_input, &QSpinBox::valueChanged,
      [duration_input](const int v) { duration_input->setRange(5, v / 2); });

  auto *buttons_box = new QWidget();
  auto *buttons_layout = new QHBoxLayout(buttons_box);
  main_layout->addWidget(buttons_box);

  auto *start_button = new QPushButton("Start");
  auto *stop_button = new QPushButton("Stop");
  stop_button->setEnabled(false);
  buttons_layout->addWidget(start_button);
  buttons_layout->addWidget(stop_button);

  auto startClicked = [&] {
    start_loop(interval_input->value(), duration_input->value(), fd);
    start_button->setEnabled(false);
    stop_button->setEnabled(true);
    window.setWindowTitle("WayClicker (Running)");
  };

  auto stopClicked = [&] {
    if (worker.joinable()) {
      worker.request_stop();
      worker.join();
    }
    start_button->setEnabled(true);
    stop_button->setEnabled(false);
    window.setWindowTitle("WayClicker (Stopped)");
  };

  QObject::connect(start_button, &QPushButton::clicked, startClicked);
  QObject::connect(stop_button, &QPushButton::clicked, stopClicked);

  HotkeyWorker hotkey_worker;

  QObject::connect(&hotkey_worker, &HotkeyWorker::registrationResult, &window,
                   [&](bool ok, const QString &msg) {
                     if (!ok) {
                       const QByteArray text = msg.toLocal8Bit();
                       std::cerr << text.constData() << std::endl;
                       QMessageBox::critical(&window, "WayClicker Error", msg);
                     }
                   });

  QObject::connect(&hotkey_worker, &HotkeyWorker::activated, &window, [&] {
    if (worker.joinable())
      stopClicked();
    else
      startClicked();
  });

  hotkey_worker.start();

  window.setFixedHeight(window.sizeHint().height());
  window.setFixedWidth(320);
  window.show();
  const int code = app.exec();
  if (worker.joinable()) {
    worker.request_stop();
    worker.join();
  }
  hotkey_worker.requestInterruption();
  hotkey_worker.wait();
  return code;
}

#include "main.moc"
