import os
import struct
import RecordTimer
import Components.ParentalControl
from Screens.Screen import Screen
from Screens.MessageBox import MessageBox
from Components.ActionMap import ActionMap
from Components.config import config
from Components.AVSwitch import AVSwitch
from Components.Console import Console
from Components.ImportChannels import ImportChannels
from Components.SystemInfo import BoxInfo, SystemInfo, MODEL, BRAND, DISPLAYMODEL
from Components.ScrambledRecordings import ScrambledRecordings
from Components.Sources.StreamService import StreamServiceList
from Components.Task import job_manager
from Tools.Directories import mediaFilesInUse
from Tools.Notifications import AddNotification
from time import time, localtime
from GlobalActions import globalActionMap
from enigma import eDVBVolumecontrol, eTimer, eDVBLocalTimeHandler, eServiceReference, eStreamServer, quitMainloop, iRecordableService, eDBoxLCD
from gettext import ngettext

inStandby = None
infoBarInstance = None
TVinStandby = None

QUIT_SHUTDOWN = 1
QUIT_REBOOT = 2
QUIT_RESTART = 3
QUIT_UPGRADE_FP = 4
QUIT_ERROR_RESTART = 5
QUIT_DEBUG_RESTART = 6
QUIT_MANUFACTURER_RESET = 7
QUIT_REBOOT_ANDROID = 12
QUIT_REBOOT_RECOVERY = 16
QUIT_UPGRADE_PROGRAM = 42
QUIT_IMAGE_RESTORE = 43
QUIT_UPGRADE_FPANEL = 44
QUIT_WOL = 45


class TVstate:  # load in Navigation
	def __init__(self):
		global TVinStandby
		if TVinStandby is not None:
			print("[Standby] only one TVstate instance is allowed!")
		TVinStandby = self
		self.hdmicec_instance = None
		try:
			import Components.HdmiCec
			self.hdmicec_instance = Components.HdmiCec.hdmi_cec.instance
			self.hdmicec_ok = self.hdmicec_instance and config.hdmicec.enabled.value
			self.hdmicec_pending = self.hdmicec_ok and getattr(self.hdmicec_instance, "tv_state_pending", True)
		except:
			self.hdmicec_ok = False
			self.hdmicec_pending = False

		if not self.hdmicec_ok:
			print('[Standby] HDMI-CEC is not enabled or unavailable !!!')

	def skipHdmiCecNow(self, value):
		if self.hdmicec_ok:
			if value is True or value is False:
				self.hdmicec_instance.tv_skip_messages = value
			elif 'zaptimer' in value:
				self.hdmicec_instance.tv_skip_messages = config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_zaptimer.value and inStandby
			elif 'zapandrecordtimer' in value:
				self.hdmicec_instance.tv_skip_messages = config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_zapandrecordtimer.value and inStandby
			elif 'wakeuppowertimer' in value:
				self.hdmicec_instance.tv_skip_messages = config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_wakeuppowertimer.value and inStandby

	def getTVstandby(self, value):
		if self.hdmicec_ok:
			if 'zaptimer' in value:
				return config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_zaptimer.value
			elif 'zapandrecordtimer' in value:
				return config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_zapandrecordtimer.value
			elif 'wakeuppowertimer' in value:
				return config.hdmicec.control_tv_wakeup.value and not config.hdmicec.tv_wakeup_wakeuppowertimer.value
			elif 'waitfortimesync' in value:
				return config.hdmicec.control_tv_wakeup.value and not (config.hdmicec.deepstandby_waitfortimesync.value and config.workaround.deeprecord.value)
		return False

	def getTVstate(self, value):
		if self.hdmicec_ok and not self.hdmicec_pending:
			if not config.hdmicec.check_tv_state.value or self.hdmicec_instance.sendMessagesIsActive():
				return False
			elif value == 'on':
				return value in self.hdmicec_instance.tv_powerstate and config.hdmicec.control_tv_standby.value
			elif value == 'standby':
				return value in self.hdmicec_instance.tv_powerstate and config.hdmicec.control_tv_wakeup.value
			elif value == 'active':
				return 'on' in self.hdmicec_instance.tv_powerstate and self.hdmicec_instance.activesource
			elif value == 'notactive':
				return 'standby' in self.hdmicec_instance.tv_powerstate or not self.hdmicec_instance.activesource
		return False

	def setTVstate(self, value):
		if self.hdmicec_instance and value in ('on', 'power'):
			self.hdmicec_instance.startupPending = False
		if self.hdmicec_ok:
			if value == 'on' or (value == 'power' and config.hdmicec.handle_deepstandby_events.value and not self.hdmicec_instance.handleTimer.isActive()):
				self.hdmicec_instance.wakeupMessages()
			elif value == 'standby':
				self.hdmicec_instance.standbyMessages()
			elif value == 'power' and not config.hdmicec.handle_deepstandby_events.value:
				self.hdmicec_instance.scheduleSystemAudioModeRequest()


tvState = TVstate()


def isInfoBarInstance():
	global infoBarInstance
	if infoBarInstance is None:
		from Screens.InfoBar import InfoBar
		if InfoBar.instance:
			infoBarInstance = InfoBar.instance
	return infoBarInstance


def checkTimeshiftRunning():
	infobar_instance = isInfoBarInstance()
	if not config.usage.check_timeshift.value or not infobar_instance:
		return False
	handler = getattr(infobar_instance.session, "ipToSAT", None)
	iptosat_timeshift = getattr(handler, "timeshift", None)
	return ((infobar_instance.timeshiftEnabled() and infobar_instance.timeshift_was_activated)
		or (iptosat_timeshift is not None and iptosat_timeshift.active()))


class StandbyScreen(Screen):
	def __init__(self, session, StandbyCounterIncrease=True):
		self.skinName = "Standby"
		Screen.__init__(self, session)
		self.avswitch = AVSwitch()

		print("[Standby] enter standby")
		SystemInfo["StandbyState"] = True

		if os.path.exists("/usr/script/standby_enter.sh"):
			Console().ePopen("/usr/script/standby_enter.sh")

		self["actions"] = ActionMap(["StandbyActions"],
		{
			"power": self.Power,
			"discrete_on": self.Power
		}, -1)

		globalActionMap.setEnabled(False)

		self.infoBarInstance = isInfoBarInstance()
		from Screens.SleepTimerEdit import isNextWakeupTime
		self.StandbyCounterIncrease = StandbyCounterIncrease
		self.standbyTimeoutTimer = eTimer()
		self.standbyTimeoutTimer.callback.append(self.standbyTimeout)
		self.standbyStopServiceTimer = eTimer()
		self.standbyStopServiceTimer.callback.append(self.stopService)
		self.standbyWakeupTimer = eTimer()
		self.standbyWakeupTimer.callback.append(self.standbyWakeup)
		self.timeHandler = None

		self.setMute()

		self.paused_service = self.paused_action = False

		self.prev_running_service = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if Components.ParentalControl.parentalControl.isProtected(self.prev_running_service):
			self.prev_running_service = eServiceReference(config.tv.lastservice.value)
		service = self.prev_running_service and self.prev_running_service.toString()
		if service:
			if "%3a//" not in service and service.rsplit(":", 1)[1].startswith("/"):
				self.paused_service = hasattr(self.session.current_dialog, "pauseService") and hasattr(self.session.current_dialog, "unPauseService") and self.session.current_dialog or self.infoBarInstance
				self.paused_action = hasattr(self.paused_service, "seekstate") and hasattr(self.paused_service, "SEEK_STATE_PLAY") and self.paused_service.seekstate == self.paused_service.SEEK_STATE_PLAY
				self.paused_action and self.paused_service.pauseService()
		if not self.paused_service:
			self.timeHandler = eDVBLocalTimeHandler.getInstance()
			if self.timeHandler.ready():
				if self.session.nav.getCurrentlyPlayingServiceOrGroup():
					self.stopService()
				else:
					self.standbyStopServiceTimer.startLongTimer(5)
				self.timeHandler = None
			else:
				self.timeHandler.m_timeUpdated.get().append(self.stopService)

		if hasattr(self.session, "pipshown") and self.session.pipshown:
			self.infoBarInstance and hasattr(self.infoBarInstance, "showPiP") and self.infoBarInstance.showPiP()
		if hasattr(self.session, "pip"):
			del self.session.pip
		self.session.pipshown = False

		self.infoBarInstance and hasattr(self.infoBarInstance, "sleepTimer") and self.infoBarInstance.sleepTimer.stop()

		if BoxInfo.getItem("scart"):
			self.avswitch.setInput("SCART")
		else:
			self.avswitch.setInput("AUX")
		if BRAND in ("dinobot",) or SystemInfo["HiSilicon"] or MODEL in ("sfx6008", "sfx6018"):
			output = "/proc/stb/hdmi/output"
			if os.path.isfile(output):
				with open(output, "w") as hdmi:
					hdmi.write("off")

		gotoShutdownTime = int(config.usage.standby_to_shutdown_timer.value)
		if gotoShutdownTime:
			self.standbyTimeoutTimer.startLongTimer(gotoShutdownTime)

		if self.StandbyCounterIncrease:  # Wakeup timer with value "yes" or "standby" (only standby mode) in SleepTimerEdit.
			gotoWakeupTime = isNextWakeupTime(True)
			if gotoWakeupTime != -1:
				curtime = localtime(time())
				if curtime.tm_year > 1970:
					wakeup_time = int(gotoWakeupTime - time())
					if wakeup_time > 0:
						self.standbyWakeupTimer.startLongTimer(wakeup_time)

		self.onFirstExecBegin.append(self.__onFirstExecBegin)
		self.onClose.append(self.__onClose)

	def Power(self):
		if os.path.exists("/usr/script/StandbyLeave.sh"):
			Console().ePopen("/usr/script/StandbyLeave.sh")
		if BRAND in ("dinobot",) or SystemInfo["HiSilicon"] or MODEL in ("sfx6008", "sfx6018"):
			output = "/proc/stb/hdmi/output"
			if os.path.isfile(output):
				with open(output, "w") as hdmi:
					hdmi.write("on")
		print("[Standby] leave standby")
		SystemInfo["StandbyState"] = False
		self.close(True)

	def __onClose(self):
		global inStandby
		inStandby = None
		self.standbyTimeoutTimer.stop()
		self.standbyStopServiceTimer.stop()
		self.standbyWakeupTimer.stop()
		self.timeHandler and self.timeHandler.m_timeUpdated.get().remove(self.stopService)
		if self.paused_service:
			self.paused_action and self.paused_service.unPauseService()
		elif self.prev_running_service:
			service = self.prev_running_service.toString()
			if config.servicelist.startupservice_onstandby.value:
				self.session.nav.playService(eServiceReference(config.servicelist.startupservice.value))
				self.infoBarInstance and self.infoBarInstance.servicelist.correctChannelNumber()
			else:
				self.session.nav.playService(self.prev_running_service)
		self.session.screen["Standby"].boolean = False
		globalActionMap.setEnabled(True)
		if RecordTimer.RecordTimerEntry.receiveRecordEvents:
			RecordTimer.RecordTimerEntry.stopTryQuitMainloop()
		self.avswitch.setInput("ENCODER")
		self.leaveMute()
		if os.path.exists("/usr/script/standby_leave.sh"):
			Console().ePopen("/usr/script/standby_leave.sh")
		if config.usage.remote_fallback_import_standby.value and not config.clientmode.enabled.value:
			ImportChannels()

	def __onFirstExecBegin(self):
		global inStandby
		inStandby = self
		self.session.screen["Standby"].boolean = True
		if self.StandbyCounterIncrease:
			config.misc.standbyCounter.value += 1

	def setMute(self):
		self.wasMuted = eDVBVolumecontrol.getInstance().isMuted()
		if not self.wasMuted:
			eDVBVolumecontrol.getInstance().volumeMute()

	def leaveMute(self):
		if not self.wasMuted:
			eDVBVolumecontrol.getInstance().volumeUnMute()

	def stopService(self):
		self.prev_running_service = self.session.nav.getCurrentlyPlayingServiceOrGroup()
		if Components.ParentalControl.parentalControl.isProtected(self.prev_running_service):
			self.prev_running_service = eServiceReference(config.tv.lastservice.value)
		self.session.nav.stopService()

	def standbyTimeout(self):
		if config.usage.standby_to_shutdown_timer_blocktime.value:
			curtime = localtime(time())
			if curtime.tm_year > 1970:  # check if the current time is valid
				curtime = (curtime.tm_hour, curtime.tm_min, curtime.tm_sec)
				begintime = tuple(config.usage.standby_to_shutdown_timer_blocktime_begin.value)
				endtime = tuple(config.usage.standby_to_shutdown_timer_blocktime_end.value)
				if begintime <= endtime and (curtime >= begintime and curtime < endtime) or begintime > endtime and (curtime >= begintime or curtime < endtime):
					duration = (endtime[0] * 3600 + endtime[1] * 60) - (curtime[0] * 3600 + curtime[1] * 60 + curtime[2])
					if duration:
						if duration < 0:
							duration += 24 * 3600
						self.standbyTimeoutTimer.startLongTimer(duration)
						return
		if self.session.screen["TunerInfo"].tuner_use_mask or mediaFilesInUse(self.session):
			self.standbyTimeoutTimer.startLongTimer(600)
		else:
			RecordTimer.RecordTimerEntry.TryQuitMainloop()

	def standbyWakeup(self):
		self.Power()

	def createSummary(self):
		return StandbySummary


class Standby(StandbyScreen):
	def __init__(self, session, StandbyCounterIncrease=True):
		if checkTimeshiftRunning():
			self.skin = """<screen position="0,0" size="0,0"/>"""
			Screen.__init__(self, session)
			self.infoBarInstance = isInfoBarInstance()
			self.StandbyCounterIncrease = StandbyCounterIncrease
			self.onFirstExecBegin.append(self.showCheckTimeshiftRunning)
			self.onHide.append(self.close)
		else:
			StandbyScreen.__init__(self, session, StandbyCounterIncrease)

	def showCheckTimeshiftRunning(self):
		self.infoBarInstance.checkTimeshiftRunning(self.showCheckTimeshiftRunningCallback, timeout=20)

	def showCheckTimeshiftRunningCallback(self, answer=False):
		if answer:
			self.onClose.append(self.goStandby)

	def goStandby(self):
		AddNotification(StandbyScreen, self.StandbyCounterIncrease)


class StandbySummary(Screen):
	skin = """
	<screen position="0,0" size="132,64">
		<widget source="global.CurrentTime" render="Label" position="0,0" size="132,64" font="Regular;40" horizontalAlignment="center">
			<convert type="ClockToText" />
		</widget>
		<widget source="session.RecordState" render="FixedLabel" text=" " position="0,0" size="132,64" zPosition="1" >
			<convert type="ConfigEntryTest">config.usage.blinking_in_standby_during_recording,True,CheckSourceBoolean</convert>
			<convert type="ConditionalShowHide">Blink</convert>
		</widget>
	</screen>"""


class QuitMainloopScreen(Screen):
	def __init__(self, session, retvalue=QUIT_SHUTDOWN):
		self.skin = """<screen name="QuitMainloopScreen" position="fill" flags="wfNoBorder">
				<ePixmap pixmap="icons/input_info.png" position="c-27,c-60" size="53,53" alphaTest="on" />
				<widget name="text" position="center,c+5" size="720,100" font="Regular;22" horizontalAlignment="center" />
			</screen>"""
		Screen.__init__(self, session)
		from Components.Label import Label
		text = {
			QUIT_SHUTDOWN: _("Your %s %s is shutting down") % (BRAND, DISPLAYMODEL),
			QUIT_REBOOT: _("Your %s %s is rebooting") % (BRAND, DISPLAYMODEL),
			QUIT_RESTART: _("The user interface of your %s %s is restarting") % (BRAND, DISPLAYMODEL),
			QUIT_UPGRADE_FP: _("Your frontprocessor will be updated\nPlease wait until your %s %s reboots\nThis may take a few minutes") % (BRAND, DISPLAYMODEL),
			QUIT_DEBUG_RESTART: _("The user interface of your %s %s is restarting in debug mode") % (BRAND, DISPLAYMODEL),
			QUIT_REBOOT_ANDROID: _("Your %s %s is rebooting into android mode") % (BRAND, DISPLAYMODEL),
			QUIT_REBOOT_RECOVERY: _("Your %s %s is rebooting into recovery mode") % (BRAND, DISPLAYMODEL),
			QUIT_UPGRADE_PROGRAM: _("Unattended update in progress\nPlease wait until your %s %s reboots\nThis may take a few minutes") % (BRAND, DISPLAYMODEL),
			QUIT_MANUFACTURER_RESET: _("Manufacturer reset in progress\nPlease wait until your %s %s restarts") % (BRAND, DISPLAYMODEL),
			QUIT_UPGRADE_FPANEL: _("Front panel your %s %s will be updated\nThis may take a few minutes") % (BRAND, DISPLAYMODEL),
			QUIT_WOL: _("Your %s %s goes to WOL") % (BRAND, DISPLAYMODEL)
		}.get(retvalue)
		self["text"] = Label(text)


inTryQuitMainloop = False


def getReasons(session, retvalue=QUIT_SHUTDOWN):
	recordings = session.nav.getRecordings()
	jobs = len(job_manager.getPendingJobs())
	reasons = []
	next_rec_time = -1
	if not recordings:
		next_rec_time = session.nav.RecordTimer.getNextRecordingTime()
	if recordings or (next_rec_time > 0 and (next_rec_time - time()) < 360):
		reasons.append(_("Recording(s) are in progress or coming up in few seconds!"))
	if jobs:
		if jobs == 1:
			job = job_manager.getPendingJobs()[0]
			reasons.append("%s: %s (%d%%)" % (job.getStatustext(), job.name, int(100 * job.progress / float(job.end))))
		else:
			reasons.append((ngettext("%d job is running in the background!", "%d jobs are running in the background!", jobs) % jobs))
	handler = getattr(session, "ipToSAT", None)
	iptosat_timeshift = getattr(handler, "timeshift", None)
	if checkTimeshiftRunning() or (iptosat_timeshift is not None and iptosat_timeshift.active()):
		reasons.append(_("You seem to be in timeshift!"))
	if [stream for stream in eStreamServer.getInstance().getConnectedClients() if stream[0] != '127.0.0.1'] or StreamServiceList:
		reasons.append(_("Client is streaming from this box!"))
	if not reasons and retvalue in (QUIT_SHUTDOWN, QUIT_REBOOT, QUIT_RESTART, QUIT_DEBUG_RESTART, QUIT_REBOOT_ANDROID, QUIT_REBOOT_RECOVERY, QUIT_UPGRADE_FP, QUIT_UPGRADE_PROGRAM, QUIT_UPGRADE_FPANEL) and mediaFilesInUse(session):
		reasons.append(_("A file from media is in use!"))
	return "\n".join(reasons)


class TryQuitMainloop(MessageBox):
	def __init__(self, session, retvalue=QUIT_SHUTDOWN, timeout=-1, default_yes=False, check_reasons=True):
		self.retval = retvalue
		self.connected = False
		self.descramble = False
		self.standbyRequested = False
		if retvalue == QUIT_SHUTDOWN and session.nav.getRecordingsCheckBeforeActivateDeepStandby():
			# Recording(s) running or coming up: the record timer will shut the box down after the recording.
			if inStandby:  # E.g. OpenWebif: close silently, the shutdown follows after the recording.
				self.skin = """<screen position="0,0" size="0,0"/>"""
				Screen.__init__(self, session)
				self.closeTimer = eTimer()
				self.closeTimer.callback.append(self.closeWithoutShutdown)
				self.closeTimer.start(0, True)
			else:  # Inform the user and enter standby instead of shutting down.
				self.standbyRequested = True
				MessageBox.__init__(self, session, _("Recording(s) are in progress or coming up in few seconds!\nEntering standby, after recording the box will shutdown."), type=MessageBox.TYPE_INFO, timeout=10, close_on_any_key=True)
				self.skinName = "MessageBoxSimple"
				self.onShow.append(self.__onShow)
				self.onHide.append(self.__onHide)
			return
		if BoxInfo.getItem("CanDescrambleInStandby"):
			scrambledRecordings = ScrambledRecordings()
			scrambledList = scrambledRecordings.readList(returnLength=True)
		else:
			scrambledList = []
		if len(scrambledList) and retvalue == QUIT_SHUTDOWN and config.recording.standbyDescrambleShutdown.value:
			duration = 0
			for scrambledListItem in scrambledList:
				duration += scrambledListItem[1]
			count = len(scrambledList)
			reason = [
				ngettext("There is %d scrambled recording, which will be unscrambled during Standby.", "There are %d scrambled recordings, which will be unscrambled during Standby.", count) % count,
				_("The process will take approximately %d minutes to complete.") % min(int(duration // 60), 2),
				_("Select 'Yes' to shut down immediately instead of starting the descramble.")
			]
			reason = f"{reason[0]} {reason[1]}\n\n{reason[2]}"
			default_yes = False
			self.descramble = True
			timeout = 30
		else:
			reason = check_reasons and getReasons(session, retvalue)
		if reason:
			text = {
				QUIT_SHUTDOWN: _("Really shutdown now?"),
				QUIT_REBOOT: _("Really reboot now?"),
				QUIT_RESTART: _("Really restart now?"),
				QUIT_UPGRADE_FP: _("Really update the frontprocessor and reboot now?"),
				QUIT_DEBUG_RESTART: _("Really restart in debug mode now?"),
				QUIT_REBOOT_ANDROID: _("Really reboot into android mode?"),
				QUIT_REBOOT_RECOVERY: _("Really reboot into recovery mode?"),
				QUIT_UPGRADE_PROGRAM: _("Really update your settop box and reboot now?"),
				QUIT_MANUFACTURER_RESET: _("Really perform a manufacturer reset now?"),
				QUIT_UPGRADE_FPANEL: _("Really update the front panel and reboot now?"),
				QUIT_WOL: _("Really WOL now?")
			}.get(retvalue, None)
			if text:
				MessageBox.__init__(self, session, "%s\n%s" % (reason, text), type=MessageBox.TYPE_YESNO, timeout=timeout, default=default_yes)
				self.skinName = "MessageBoxSimple"
				session.nav.record_event.append(self.getRecordEvent)
				self.connected = True
				self.onShow.append(self.__onShow)
				self.onHide.append(self.__onHide)
				return
		self.skin = """<screen position="0,0" size="0,0"/>"""
		Screen.__init__(self, session)
		self.close(True)

	def getRecordEvent(self, recservice, event):
		if event == iRecordableService.evEnd:
			recordings = self.session.nav.getRecordings()
			if not recordings:  # no more recordings exist
				if self.descramble:
					return
				rec_time = self.session.nav.RecordTimer.getNextRecordingTime()
				if rec_time > 0 and (rec_time - time()) < 360:
					self.timeout = 360
					self.timer.start(1000)
				elif not getReasons(self.session, self.retval):
					self.close(True)  # immediate shutdown
		elif event == iRecordableService.evStart:
			self.stopTimer("Recording started")

	def closeWithoutShutdown(self):
		print("[Standby] Recording(s) running or coming up, shutdown will follow after the recording.")
		Screen.close(self, False)

	def close(self, value):
		if self.standbyRequested:
			self.standbyRequested = False
			AddNotification(Standby)
			MessageBox.close(self, False)
			return
		if self.connected:
			self.connected = False
			self.session.nav.record_event.remove(self.getRecordEvent)
		if value:
			self.hide()
			if self.retval == QUIT_SHUTDOWN:
				config.misc.DeepStandby.value = True
				if not inStandby:
					if os.path.exists("/usr/script/standby_enter.sh"):
						Console().ePopen("/usr/script/standby_enter.sh")
			elif not inStandby:
				config.misc.RestartUI.value = True
				config.misc.RestartUI.save()
			if SystemInfo["Display"] and SystemInfo["LCDMiniTV"]:
				print("[Standby] LCDminiTV off")
				eDBoxLCD.getInstance().setLCDMode("0")
			if MODEL == "vusolo4k":
				oled_brightness = "/proc/stb/fp/oled_brightness"
				if os.path.isfile(oled_brightness):
					print("[Standby] Brightness OLED off")
					with open(oled_brightness, "w") as oled:
						oled.write("0")
			self.quitMainloop()
		else:
			if self.descramble:
				from Components.PvrDescrambleConvert import pvr_descramble_convert
				if pvr_descramble_convert.scrambledRecordsLeft():
					self.session.open(Standby)
			MessageBox.close(self, False)

	def quitMainloop(self):
		self.session.nav.stopService()
		self.quitScreen = self.session.instantiateDialog(QuitMainloopScreen, retvalue=self.retval)
		self.quitScreen.show()
		quitMainloop(self.retval)

	def __onShow(self):
		global inTryQuitMainloop
		inTryQuitMainloop = True

	def __onHide(self):
		global inTryQuitMainloop
		inTryQuitMainloop = False

	def createSummary(self):  # Suppress the normal MessageBox MessageBoxSummary screen.
		return None


class SwitchToAndroid(Screen):
	def __init__(self, session):
		self.session = session
		Screen.__init__(self, session)
		self["myActionMap"] = ActionMap(["SetupActions", "ColorActions"],
		{
			"ok": self.goAndroid,
			"cancel": self.close,
		}, -1)
		self.onShown.append(self.switchAndroid)

	def goAndroid(self, answer):
		from Screens.Standby import TryQuitMainloop
		if answer:
			with open('/dev/block/by-name/flag', 'wb') as f:
				f.write(struct.pack("B", 0))
			self.session.open(TryQuitMainloop, 2)
		else:
			self.close()

	def switchAndroid(self):
		self.onShown.remove(self.switchAndroid)
		self.session.openWithCallback(self.goAndroid, MessageBox, _("\n Do you want to switch to Android?"))
