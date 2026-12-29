#include "engine/platform/StartWindow.h"
#include <algorithm>
#include <utility>

/// No window before this many milliseconds, nor when the rest should take less.
static constexpr uint32_t DELAY_MS = 300;

/// The steps of the bar are counted in 32 bits.
static uint32_t StepsOf(uint64_t bytes, uint64_t total) {
    constexpr uint64_t STEPS = 1'000'000;
    return total ? static_cast<uint32_t>(static_cast<double>(std::min(bytes, total)) / static_cast<double>(total) * STEPS) : 0;
}

void StartWindow::ShowDownload(Work work) {
    const std::scoped_lock lock(this->m_lock);
    this->m_download = std::move(work);
    this->Show();
}

void StartWindow::ShowPreparation(Work work) {
    const std::scoped_lock lock(this->m_lock);
    this->m_preparation = std::move(work);
    this->Show();
}

void StartWindow::ExpectPreparation(uint64_t total) {
    const std::scoped_lock lock(this->m_lock);
    this->m_expected = total;
}

void StartWindow::SetCancelLabel(const std::string& label) {
    const std::scoped_lock lock(this->m_lock);

    if (std::exchange(this->m_cancelLabel, label) != label && this->m_window) {
        this->m_window->SetCancelLabel(label);
    }
}

void StartWindow::Show() {
    // One of the two has begun and does not know yet how much there is.
    const bool isKnown = this->m_download.total || (this->m_download.text.empty() && this->m_preparation.total);
    const uint64_t preparation = std::max(this->m_preparation.total, this->m_expected);
    const uint64_t total = isKnown ? this->m_download.total + preparation : 0;
    const uint64_t done = std::min(this->m_download.done, this->m_download.total) + std::min(this->m_preparation.done, preparation);
    const uint32_t steps = StepsOf(total, total);
    const std::string& text = this->m_download.text.empty() ? this->m_preparation.text : this->m_download.text;

    if (!this->m_window) {
        if (text.empty()) {
            return;
        }

        this->m_window = std::make_unique<ProgressWindow>(ProgressWindow::Description{ .title = this->m_title, .message = text, .cancelLabel = this->m_cancelLabel, .total = steps, .canCancel = true, .delay = DELAY_MS });
    }

    this->m_window->Update(StepsOf(done, total), steps, text.empty() ? nullptr : text.c_str());
}

bool StartWindow::Cancelled() const {
    const std::scoped_lock lock(this->m_lock);
    return this->m_window && this->m_window->Cancelled();
}

bool StartWindow::Shown() const {
    const std::scoped_lock lock(this->m_lock);
    return this->m_window && this->m_window->Shown();
}

bool StartWindow::CloseUnseen() {
    const std::scoped_lock lock(this->m_lock);

    if (this->m_window && this->m_window->Shown()) {
        return false;
    }

    this->m_window.reset();
    return true;
}

void StartWindow::Close() {
    const std::scoped_lock lock(this->m_lock);
    this->m_window.reset();
    this->m_download = {};
    this->m_preparation = {};
}
