# Copyright Epic Games, Inc. All Rights Reserved.

import datetime
from enum import IntEnum
from io import StringIO
import logging
import os
import re
import sys
import tempfile
from typing import cast, Optional

from PySide6 import QtCore


DEFAULT_LOGGER_NAME = 'switchboard'
LOGGING_FMT = '%(asctime)s [%(levelname)-8s] <%(name)s>: %(message)s'


class SBLevels(IntEnum):
    MESSAGE = logging.DEBUG - 2
    OSC = logging.DEBUG - 1
    SUCCESS = logging.INFO + 2


class QtHandler(logging.Handler):
    LEADING_SPACES_RE = re.compile(r'^( +)', re.MULTILINE)

    def __init__(self):
        super().__init__()
        self.formatter = logging.Formatter()

    def emit(self, record: logging.LogRecord):
        html_record = self.format(record)
        ConsoleStream.stdout().write(html_record)
        ConsoleStream.stderr().write(html_record)

    def format(self, record: logging.LogRecord):
        match record.levelno:
            case logging.DEBUG:
                initial = 'D'
                color = '#66D9EF'
            case logging.INFO:
                initial = 'I'
                color = 'white'
            case logging.WARNING:
                initial = 'W'
                color = 'yellow'  # E6DB74
            case logging.CRITICAL:
                initial = 'C'
                color = '#FD971F'
            case logging.ERROR:
                initial = 'D'
                color = '#F92672'
            case SBLevels.OSC:
                initial = 'O'
                color = '#4F86C6'
            case SBLevels.MESSAGE:
                initial = 'M'
                color = '#7b92ad'
            case SBLevels.SUCCESS:
                initial = 'S'
                color = '#A6E22E'
            case _:
                initial = '?'
                color = '#ff00ff'

        time_str = datetime.datetime.now().strftime('%H:%M:%S')
        msg = self.formatter.format(record) if self.formatter else record.getMessage()

        # HTML escapes
        msg = re.sub(self.LEADING_SPACES_RE, lambda m: '&nbsp;' * len(m.group(1)), msg)
        msg = msg.replace('<', '&lt;')
        msg = msg.replace('\n', '<br>')

        logger_name = f" &lt;{record.name}>" if record.name != DEFAULT_LOGGER_NAME else ""

        return f"""
        <span style="margin: 0px; display: block">
            <font color="grey">
                [{time_str}] [{initial}]{logger_name}:
            </font>
            <font color="{color}">{msg}</font>
        </span>
        """


class ConsoleStream(QtCore.QObject):
    _stdout = None
    _stderr = None
    message_written = QtCore.Signal(str)

    def write(self, message):
        if not self.signalsBlocked():
            self.message_written.emit(message)

    @staticmethod
    def stdout():
        if not ConsoleStream._stdout:
            ConsoleStream._stdout = ConsoleStream()
            sys.stdout = ConsoleStream._stdout
        return ConsoleStream._stdout

    @staticmethod
    def stderr():
        if not ConsoleStream._stderr:
            ConsoleStream._stderr = ConsoleStream()
            sys.stdout = ConsoleStream._stderr
        return ConsoleStream._stderr

    def flush(self):
        pass


class SBLogger(logging.getLoggerClass()):
    """ Adds convenience functions for our custom verbosity levels. """

    def __init__(self, name: str, level: int = logging.NOTSET):
        super().__init__(name, level)

        self.file_handler: Optional[logging.FileHandler] = None
        self.log_path: Optional[str] = None

    def success(self, message, *args, **kwargs):
        self.log(SBLevels.SUCCESS, message, *args, **kwargs)

    def osc(self, message, *args, **kwargs):
        self.log(SBLevels.OSC, message, *args, **kwargs)

    def message(self, message, *args, **kwargs):
        self.log(SBLevels.MESSAGE, message, *args, **kwargs)

    def enable_file_logging(self, log_path: Optional[str] = None):
        if not log_path:
            DEFAULT_LOG_PATH = os.path.join(tempfile.gettempdir(), 'switchboard')
            if not os.path.isdir(DEFAULT_LOG_PATH):
                os.makedirs(DEFAULT_LOG_PATH)
            datetime_suffix = datetime.datetime.now().strftime('%Y-%m-%d_%H-%M-%S')
            self.log_path = os.path.join(DEFAULT_LOG_PATH, f"switchboard_{datetime_suffix}.log")
        else:
            self.log_path = log_path
        self.file_handler = logging.FileHandler(self.log_path)
        self.file_handler.setFormatter(logging.Formatter(fmt=LOGGING_FMT))
        self.file_handler.setLevel(logging.DEBUG)  # Log everything.
        logging.getLogger().addHandler(self.file_handler)  # Add to root.

    def disable_file_logging(self):
        self.log_path = None
        if not self.file_handler:
            return self.warning("No file handler found!")
        self.removeHandler(self.file_handler)
        self.file_handler.close()

    def save_log_file(self) -> Optional[str]:
        if self.log_path is not None:
            with open(self.log_path, 'w', encoding='utf-8') as file:
                file.write(_LOG_STREAM.getvalue())
            return self.log_path


logging.basicConfig(level=logging.DEBUG, format=LOGGING_FMT)
logging.addLevelName(SBLevels.OSC, 'OSC')
logging.addLevelName(SBLevels.SUCCESS, 'SUCCESS')
logging.addLevelName(SBLevels.MESSAGE, 'MESSAGE')

logging.setLoggerClass(SBLogger)
LOGGER = cast(SBLogger, logging.getLogger(DEFAULT_LOGGER_NAME))

# Add our handlers to the root
ROOT_LOGGER = logging.getLogger()

QT_HANDLER = QtHandler()
ROOT_LOGGER.addHandler(QT_HANDLER)

# FIXME?: This seems kind of redundant.
_LOG_STREAM = StringIO()
LOG_STREAM_HANDLER = logging.StreamHandler(_LOG_STREAM)
LOG_STREAM_HANDLER.setFormatter(logging.Formatter(fmt=LOGGING_FMT))
LOG_STREAM_HANDLER.setLevel(logging.DEBUG)
ROOT_LOGGER.addHandler(LOG_STREAM_HANDLER)
