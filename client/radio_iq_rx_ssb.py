#!/usr/bin/env python3
# -*- coding: utf-8 -*-

#
# SPDX-License-Identifier: GPL-3.0
#
# GNU Radio Python Flow Graph
# Title: SSB RX (+-16 kHz view)
# Author: singsong
# GNU Radio version: 3.10.12.0

from PyQt5 import Qt
from gnuradio import qtgui
from PyQt5 import QtCore
from PyQt5.QtCore import QObject, pyqtSlot
from gnuradio import analog
from gnuradio import audio
from gnuradio import blocks
from gnuradio import filter
from gnuradio.filter import firdes
from gnuradio import gr
from gnuradio.fft import window
import sys
import signal
from PyQt5 import Qt
from argparse import ArgumentParser
from gnuradio.eng_arg import eng_float, intx
from gnuradio import eng_notation
from gnuradio import network
import sip
import threading



class radio_iq_rx_ssb(gr.top_block, Qt.QWidget):

    def __init__(self):
        gr.top_block.__init__(self, "SSB RX (+-16 kHz view)", catch_exceptions=True)
        Qt.QWidget.__init__(self)
        self.setWindowTitle("SSB RX (+-16 kHz view)")
        qtgui.util.check_set_qss()
        try:
            self.setWindowIcon(Qt.QIcon.fromTheme('gnuradio-grc'))
        except BaseException as exc:
            print(f"Qt GUI: Could not set Icon: {str(exc)}", file=sys.stderr)
        self.top_scroll_layout = Qt.QVBoxLayout()
        self.setLayout(self.top_scroll_layout)
        self.top_scroll = Qt.QScrollArea()
        self.top_scroll.setFrameStyle(Qt.QFrame.NoFrame)
        self.top_scroll_layout.addWidget(self.top_scroll)
        self.top_scroll.setWidgetResizable(True)
        self.top_widget = Qt.QWidget()
        self.top_scroll.setWidget(self.top_widget)
        self.top_layout = Qt.QVBoxLayout(self.top_widget)
        self.top_grid_layout = Qt.QGridLayout()
        self.top_layout.addLayout(self.top_grid_layout)

        self.settings = Qt.QSettings("gnuradio/flowgraphs", "radio_iq_rx_ssb")

        try:
            geometry = self.settings.value("geometry")
            if geometry:
                self.restoreGeometry(geometry)
        except BaseException as exc:
            print(f"Qt GUI: Could not restore geometry: {str(exc)}", file=sys.stderr)
        self.flowgraph_started = threading.Event()

        ##################################################
        # Variables
        ##################################################
        self.value = value = 0
        self.sideband = sideband = 1
        self.samp_rate = samp_rate = 64e3
        self.bb_rate = bb_rate = 8000

        ##################################################
        # Blocks
        ##################################################

        self._value_range = qtgui.Range(-samp_rate//2, samp_rate//2, 1, 0, 200)
        self._value_win = qtgui.RangeWidget(self._value_range, self.set_value, "'value'", "counter_slider", float, QtCore.Qt.Horizontal)
        self.top_layout.addWidget(self._value_win)
        # Create the options list
        self._sideband_options = [1, -1]
        # Create the labels list
        self._sideband_labels = ['USB', 'LSB']
        # Create the combo box
        # Create the radio buttons
        self._sideband_group_box = Qt.QGroupBox("Sideband" + ": ")
        self._sideband_box = Qt.QHBoxLayout()
        class variable_chooser_button_group(Qt.QButtonGroup):
            def __init__(self, parent=None):
                Qt.QButtonGroup.__init__(self, parent)
            @pyqtSlot(int)
            def updateButtonChecked(self, button_id):
                self.button(button_id).setChecked(True)
        self._sideband_button_group = variable_chooser_button_group()
        self._sideband_group_box.setLayout(self._sideband_box)
        for i, _label in enumerate(self._sideband_labels):
            radio_button = Qt.QRadioButton(_label)
            self._sideband_box.addWidget(radio_button)
            self._sideband_button_group.addButton(radio_button, i)
        self._sideband_callback = lambda i: Qt.QMetaObject.invokeMethod(self._sideband_button_group, "updateButtonChecked", Qt.Q_ARG("int", self._sideband_options.index(i)))
        self._sideband_callback(self.sideband)
        self._sideband_button_group.buttonClicked[int].connect(
            lambda i: self.set_sideband(self._sideband_options[i]))
        self.top_layout.addWidget(self._sideband_group_box)
        self.view_decim = filter.fir_filter_ccf(
            2,
            firdes.low_pass(
                1,
                samp_rate,
                15000,
                1500,
                window.WIN_HAMMING,
                6.76))
        self.view_decim.set_max_output_buffer(2048)
        self.to_audio = blocks.complex_to_real(1)
        self.to_audio.set_max_output_buffer(512)
        self.ssb_filter = filter.fir_filter_ccc(
            1,
            firdes.complex_band_pass(
                1,
                bb_rate,
                ((300 if sideband > 0 else -3000)),
                ((3000 if sideband > 0 else -300)),
                200,
                window.WIN_HAMMING,
                6.76))
        self.ssb_filter.set_max_output_buffer(512)
        self.resamp_48k = filter.rational_resampler_fff(
                interpolation=6,
                decimation=1,
                taps=[],
                fractional_bw=0)
        self.resamp_48k.set_max_output_buffer(2048)
        self.qtgui_freq_sink_x_0 = qtgui.freq_sink_c(
            2048, #size
            window.WIN_BLACKMAN_hARRIS, #wintype
            0, #fc
            (samp_rate / 2), #bw
            "+-16 kHz around the LO (32 kS/s, 15.6 Hz bins)", #name
            1,
            None # parent
        )
        self.qtgui_freq_sink_x_0.set_update_time(0.05)
        self.qtgui_freq_sink_x_0.set_y_axis((-140), 10)
        self.qtgui_freq_sink_x_0.set_y_label('Relative Gain', 'dB')
        self.qtgui_freq_sink_x_0.set_trigger_mode(qtgui.TRIG_MODE_FREE, 0.0, 0, "")
        self.qtgui_freq_sink_x_0.enable_autoscale(False)
        self.qtgui_freq_sink_x_0.enable_grid(True)
        self.qtgui_freq_sink_x_0.set_fft_average(1.0)
        self.qtgui_freq_sink_x_0.enable_axis_labels(True)
        self.qtgui_freq_sink_x_0.enable_control_panel(False)
        self.qtgui_freq_sink_x_0.set_fft_window_normalized(False)



        labels = ['', '', '', '', '',
            '', '', '', '', '']
        widths = [1, 1, 1, 1, 1,
            1, 1, 1, 1, 1]
        colors = ["blue", "red", "green", "black", "cyan",
            "magenta", "yellow", "dark red", "dark green", "dark blue"]
        alphas = [1.0, 1.0, 1.0, 1.0, 1.0,
            1.0, 1.0, 1.0, 1.0, 1.0]

        for i in range(1):
            if len(labels[i]) == 0:
                self.qtgui_freq_sink_x_0.set_line_label(i, "Data {0}".format(i))
            else:
                self.qtgui_freq_sink_x_0.set_line_label(i, labels[i])
            self.qtgui_freq_sink_x_0.set_line_width(i, widths[i])
            self.qtgui_freq_sink_x_0.set_line_color(i, colors[i])
            self.qtgui_freq_sink_x_0.set_line_alpha(i, alphas[i])

        self._qtgui_freq_sink_x_0_win = sip.wrapinstance(self.qtgui_freq_sink_x_0.qwidget(), Qt.QWidget)
        self.top_layout.addWidget(self._qtgui_freq_sink_x_0_win)
        self.network_udp_source_0 = network.udp_source(gr.sizeof_gr_complex, 1, 2001, 0, 512, False, False, False)
        self.network_udp_source_0.set_max_output_buffer(2048)
        self.lpf_decim = filter.fir_filter_ccf(
            (int(samp_rate // bb_rate)),
            firdes.low_pass(
                1,
                samp_rate,
                3400,
                1000,
                window.WIN_HAMMING,
                6.76))
        self.lpf_decim.set_max_output_buffer(512)
        self.dc_block = filter.dc_blocker_cc(1024, True)
        self.dc_block.set_max_output_buffer(2048)
        self.blocks_multiply_xx_0 = blocks.multiply_vcc(1)
        self.blocks_multiply_xx_0.set_max_output_buffer(2048)
        self.audio_sink_0 = audio.sink(48000, '', False)
        self.analog_sig_source_x_0 = analog.sig_source_c(samp_rate, analog.GR_COS_WAVE, value, 1, 0, 0)


        ##################################################
        # Connections
        ##################################################
        self.connect((self.analog_sig_source_x_0, 0), (self.blocks_multiply_xx_0, 1))
        self.connect((self.blocks_multiply_xx_0, 0), (self.lpf_decim, 0))
        self.connect((self.blocks_multiply_xx_0, 0), (self.view_decim, 0))
        self.connect((self.dc_block, 0), (self.blocks_multiply_xx_0, 0))
        self.connect((self.lpf_decim, 0), (self.ssb_filter, 0))
        self.connect((self.network_udp_source_0, 0), (self.dc_block, 0))
        self.connect((self.resamp_48k, 0), (self.audio_sink_0, 0))
        self.connect((self.ssb_filter, 0), (self.to_audio, 0))
        self.connect((self.to_audio, 0), (self.resamp_48k, 0))
        self.connect((self.view_decim, 0), (self.qtgui_freq_sink_x_0, 0))


    def closeEvent(self, event):
        self.settings = Qt.QSettings("gnuradio/flowgraphs", "radio_iq_rx_ssb")
        self.settings.setValue("geometry", self.saveGeometry())
        self.stop()
        self.wait()

        event.accept()

    def get_value(self):
        return self.value

    def set_value(self, value):
        self.value = value
        self.analog_sig_source_x_0.set_frequency(self.value)

    def get_sideband(self):
        return self.sideband

    def set_sideband(self, sideband):
        self.sideband = sideband
        self._sideband_callback(self.sideband)
        self.ssb_filter.set_taps(firdes.complex_band_pass(1, self.bb_rate, ((300 if self.sideband > 0 else -3000)), ((3000 if self.sideband > 0 else -300)), 200, window.WIN_HAMMING, 6.76))

    def get_samp_rate(self):
        return self.samp_rate

    def set_samp_rate(self, samp_rate):
        self.samp_rate = samp_rate
        self.analog_sig_source_x_0.set_sampling_freq(self.samp_rate)
        self.qtgui_freq_sink_x_0.set_frequency_range(0, (self.samp_rate / 2))
        self.lpf_decim.set_taps(firdes.low_pass(1, self.samp_rate, 3400, 1000, window.WIN_HAMMING, 6.76))
        self.view_decim.set_taps(firdes.low_pass(1, self.samp_rate, 15000, 1500, window.WIN_HAMMING, 6.76))

    def get_bb_rate(self):
        return self.bb_rate

    def set_bb_rate(self, bb_rate):
        self.bb_rate = bb_rate
        self.ssb_filter.set_taps(firdes.complex_band_pass(1, self.bb_rate, ((300 if self.sideband > 0 else -3000)), ((3000 if self.sideband > 0 else -300)), 200, window.WIN_HAMMING, 6.76))




def main(top_block_cls=radio_iq_rx_ssb, options=None):

    qapp = Qt.QApplication(sys.argv)

    tb = top_block_cls()

    tb.start()
    tb.flowgraph_started.set()

    tb.show()

    def sig_handler(sig=None, frame=None):
        tb.stop()
        tb.wait()

        Qt.QApplication.quit()

    signal.signal(signal.SIGINT, sig_handler)
    signal.signal(signal.SIGTERM, sig_handler)

    timer = Qt.QTimer()
    timer.start(500)
    timer.timeout.connect(lambda: None)

    qapp.exec_()

if __name__ == '__main__':
    main()
