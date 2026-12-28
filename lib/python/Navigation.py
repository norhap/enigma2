from enigma import eServiceCenter, eServiceReference, pNavigation, getBestPlayableServiceReference, iPlayableService, iServiceInformation, setPreferredTuner, eStreamServer, iRecordableService, iRecordableServicePtr, eDVBLocalTimeHandler, eTimer, getDVBIFallbackService, getDVBIPlaybackService, getDVBIServiceAvailability
from Components.ImportChannels import ImportChannels
from Components.ParentalControl import parentalControl
from Components.SystemInfo import SystemInfo
from Components.config import config, configfile
from Components.RecordingConfig import recType
from Components.ServiceEventTracker import ServiceEventTracker
from Tools.BoundFunction import boundFunction
from Tools.Alternatives import ResolveCiAlternative
from Tools.Notifications import AddNotification
from time import time
import PowerTimer
import RecordTimer
import Screens.Standby
import NavigationInstance
from ServiceReference import ServiceReference, isPlayableForCur
from Screens.InfoBar import InfoBar
from Screens.Toast import Toast
from os.path import exists
from sys import modules
from Screens.InfoBarGenerics import streamrelay
from Components.PluginComponent import plugins
from Plugins.Plugin import PluginDescriptor
from Tools.StbHardware import getFPWasTimerWakeup

# TODO: remove pNavgation, eNavigation and rewrite this stuff in python.


class Navigation:
	playServiceExtensions = []
	recordServiceExtensions = []
	supportsServiceDataPlayback = True

	def __init__(self, nextRecordTimerAfterEventActionAuto=False, nextPowerManagerAfterEventActionAuto=False):
		if NavigationInstance.instance is not None:
			raise NavigationInstance.instance

		NavigationInstance.instance = self
		self.ServiceHandler = eServiceCenter.getInstance()

		Screens.Standby.TVstate()
		self.pnav = pNavigation()
		self.pnav.m_event.get().append(self.dispatchEvent)
		self.pnav.m_record_event.get().append(self.dispatchRecordEvent)
		self.activeStreamings = []
		self.activeStreamingsByClient = {}
		eStreamServer.getInstance().streamStatusChanged.get().append(self.streamStatusChangedCB)
		self.event = []
		self.record_event = []
		self.currentlyPlayingServiceReference = None
		self.currentlyPlayingServiceOrGroup = None
		self.currentlyPlayingService = None
		self.originalPlayingServiceReference = None
		self.hybridPlaybackService = None
		self.dvbiFailureTimer = None
		self.dvbiFailureService = None
		self.dvbiPlaybackService = None
		self.skipServiceReferenceReset = False
		self.isCurrentServiceStreamRelay = False
		self.firstStart = True
		self.retryServicePlayTimer = None
		self.streamRetryTimer = None
		self.streamRetryService = None
		self.streamRetryCount = 0
		self.RecordTimer = RecordTimer.RecordTimer()
		self.PowerTimer = PowerTimer.PowerTimer()
		self.__wasTimerWakeup = False
		self.__nextRecordTimerAfterEventActionAuto = nextRecordTimerAfterEventActionAuto
		self.__nextPowerManagerAfterEventActionAuto = nextPowerManagerAfterEventActionAuto
		if getFPWasTimerWakeup():
			self.__wasTimerWakeup = True
			self._processTimerWakeup()

		self.__isRestartUI = config.misc.RestartUI.value
		startup_to_standby = config.usage.startup_to_standby.value
		wakeup_time_type = config.misc.prev_wakeup_time_type.value
		if config.usage.remote_fallback_import_restart.value and not config.clientmode.enabled.value:
			ImportChannels()
		if config.clientmode.enabled.value and config.clientmode_import_restart.value:
			import Components.ChannelsImporter
			Components.ChannelsImporter.autostart()
		if self.__wasTimerWakeup:
			if wakeup_time_type == 3 and not config.misc.isNextRecordTimerAfterEventActionAuto.value:  # "inStandby". Do not execute setWasInDeepStandby static method if recording exists.
				RecordTimer.RecordTimerEntry.setWasInDeepStandby()
		if config.misc.RestartUI.value:
			config.misc.RestartUI.value = False
			config.misc.RestartUI.save()
			configfile.save()
		else:
			if config.usage.remote_fallback_import.value and not config.usage.remote_fallback_import_restart.value:
				ImportChannels()
			if startup_to_standby == "yes" or self.__wasTimerWakeup and config.misc.prev_wakeup_time.value and (wakeup_time_type == 0 or wakeup_time_type == 1 or (wakeup_time_type == 3 and startup_to_standby == "except")):
				if not Screens.Standby.inTryQuitMainloop:
					self.standbytimer = eTimer()
					self.standbytimer.callback.append(self.gotostandby)
					self.standbytimer.start(15000, True)  # Time increse 15 second for standby.

	def _processTimerWakeup(self):
		now = time()
		timeHandlerCallbacks = eDVBLocalTimeHandler.getInstance().m_timeUpdated.get()
		if self.__nextRecordTimerAfterEventActionAuto and now < eDVBLocalTimeHandler.timeOK:
			print('[Navigation] RECTIMER: wakeup to standby but system time not set.')
			if self._processTimerWakeup not in timeHandlerCallbacks:
				timeHandlerCallbacks.append(self._processTimerWakeup)
			return
		if self._processTimerWakeup in timeHandlerCallbacks:
			timeHandlerCallbacks.remove(self._processTimerWakeup)

		if self.__nextRecordTimerAfterEventActionAuto and abs(self.RecordTimer.getNextRecordingTime() - now) <= 360:
			print('[Navigation] RECTIMER: wakeup to standby detected.')
			with open("/tmp/was_rectimer_wakeup", "w") as f:
				f.write("1")
			# as we woke the box to record, place the box in standby.
			self.standbytimer = eTimer()
			self.standbytimer.callback.append(self.gotostandby)
			self.standbytimer.start(15000, True)

		elif self.__nextPowerManagerAfterEventActionAuto:
			print('[Navigation] POWERTIMER: wakeup to standby detected.')
			with open("/tmp/was_powertimer_wakeup", "w") as f:
				f.write("1")
			# as a PowerTimer WakeToStandby was actiond to it.
			self.standbytimer = eTimer()
			self.standbytimer.callback.append(self.gotostandby)
			self.standbytimer.start(15000, True)

	def wasTimerWakeup(self):
		return self.__wasTimerWakeup

	def gotostandby(self):
		print('[Navigation] TIMER: now entering standby')
		AddNotification(Screens.Standby.Standby)

	def isRestartUI(self):
		return self.__isRestartUI

	def dispatchEvent(self, i):
		if i == iPlayableService.evStreamError:
			self.scheduleStreamRetry()
		elif i == iPlayableService.evEOF and self.streamRetryService is not None:
			return  # Do not let the failed stream's EOF pause the pending retry.
		elif i in (iPlayableService.evGstreamerTeardownWait, iPlayableService.evGstreamerTeardownWaitEnd):
			if Toast.instance:
				if i == iPlayableService.evGstreamerTeardownWait:
					Toast.instance.showToast(_("The previous stream is closing. Please..."), Toast.TYPE_INFO, 10, replaceId="GstreamerTeardown")
				else:
					Toast.instance.removeToast("GstreamerTeardown")
			else:
				print("[Navigation] Toast unavailable for GStreamer teardown notification")
		for x in self.event:
			x(i)
		if i == iPlayableService.evEnd:
			self.hybridPlaybackService = None
			if not self.skipServiceReferenceReset:
				self.currentlyPlayingServiceReference = None
				self.currentlyPlayingServiceOrGroup = None
			self.currentlyPlayingService = None

	def dispatchRecordEvent(self, rec_service, event):
		# print "[Navigation] record_event", rec_service, event
		for x in self.record_event:
			x(rec_service, event)

	def cancelStreamRetry(self, reset=True):
		if self.streamRetryTimer:
			self.streamRetryTimer.stop()
		self.streamRetryService = None
		if reset:
			self.streamRetryCount = 0

	def getStreamRetryService(self):
		bar = InfoBar.instance
		ref = self.currentlyPlayingServiceOrGroup
		streamRef = self.hybridPlaybackService or ref
		if (not bar or ServiceEventTracker.getActiveInfoBar() is not bar or Screens.Standby.inStandby
			or self.isCurrentServiceDVBI or self.isCurrentServiceStreamRelay
			or not ref or ref.flags & eServiceReference.isGroup or streamRef.type != 4097
			or not streamRef.getPath().lower().startswith(("http://", "https://"))
			or bar.seekstate != bar.SEEK_STATE_PLAY):
			return None
		service = self.getCurrentService()
		seek = service and service.seek()
		if not seek:
			return None
		length = seek.getLength()
		if not length[0] and length[1] > 0:
			return None  # A finite HTTP movie must not restart from the beginning.
		timeshift = service.timeshift()
		if timeshift and timeshift.isTimeshiftEnabled():
			return None
		return service, self.currentlyPlayingServiceReference, ref

	def scheduleStreamRetry(self):
		if self.streamRetryService is not None:
			return
		pending = self.getStreamRetryService()
		if pending is None:
			return
		if self.streamRetryCount >= 3:
			if self.streamRetryCount == 3:
				InfoBar.instance.session.showError(_("Unable to reconnect to the stream. Please try the channel again later."))
				self.streamRetryCount += 1
			return
		self.streamRetryService = pending
		if self.streamRetryTimer is None:
			self.streamRetryTimer = eTimer()
			self.streamRetryTimer.callback.append(self.retryStream)
		# Recreate the service outside its native event callback, as on a zap.
		self.streamRetryTimer.start(2000 << self.streamRetryCount, True)

	def cancelDVBIFailure(self):
		if self.dvbiFailureTimer:
			self.dvbiFailureTimer.stop()
		self.dvbiFailureService = None

	def scheduleDVBIFailure(self):
		live = self.currentlyPlayingServiceReference
		logical = self.currentlyPlayingServiceOrGroup
		ipFailure = self.isCurrentServiceDVBI and self.dvbiPlaybackService and getDVBIServiceAvailability(self.dvbiPlaybackService)
		if not live or not logical or logical.flags & eServiceReference.isGroup or not (ipFailure or getDVBIFallbackService(live, True)):
			return False
		service = self.getCurrentService()
		timeshift = service and service.timeshift()
		if not service or (timeshift and timeshift.isTimeshiftEnabled()):
			return False
		if self.dvbiFailureService is None:
			self.dvbiFailureService = (service, live, logical, self.dvbiPlaybackService if ipFailure else None)
			if self.dvbiFailureTimer is None:
				self.dvbiFailureTimer = eTimer()
				self.dvbiFailureTimer.callback.append(self.retryDVBIFailure)
			# Never destroy the native service inside its own signal callback.
			self.dvbiFailureTimer.start(0, True)
		return True

	def retryDVBIFailure(self):
		pending = self.dvbiFailureService
		self.cancelDVBIFailure()
		if pending is None:
			return
		service, live, logical, failedIp = pending
		if service is not self.getCurrentService() or live != self.currentlyPlayingServiceReference or logical != self.currentlyPlayingServiceOrGroup:
			return  # A zap/stop or another player superseded this failure.
		timeshift = service.timeshift()
		if failedIp and not (timeshift and timeshift.isTimeshiftEnabled()):
			unavailable = getDVBIServiceAvailability(failedIp) < 0
			nextService = getDVBIPlaybackService(logical, eServiceReference() if unavailable else failedIp)
			if nextService is not None:
				self.playService(logical, forceRestart=True, dvbiTarget=nextService)
			else:
				self.stopService()
				if InfoBar.instance:
					InfoBar.instance.session.showInfo(_("This channel is currently off air.") if unavailable else _("No further DVB-I alternative is available."), timeout=8)
			return
		if (timeshift and timeshift.isTimeshiftEnabled()) or not getDVBIFallbackService(live, True):
			for callback in self.event:
				callback(iPlayableService.evTuneFailed)
			return
		print("[Navigation] DVB-I: reception failed, switching live service to its registered IP alternative.")
		self.playService(logical, forceRestart=True, dvbiFallback=True)

	def retryStream(self):
		pending = self.streamRetryService
		self.cancelStreamRetry(reset=False)
		if pending is None or pending != self.getStreamRetryService():
			return  # Stopped, zapped, paused, in standby or another player took over.
		self.streamRetryCount += 1
		print(f"[Navigation] Reconnecting HTTP stream (attempt {self.streamRetryCount}/3).")
		self.playService(pending[2], forceRestart=True, streamRetry=True)

	def cancelServiceRetry(self):
		if self.retryServicePlayTimer and self.retryServicePlayTimer.isActive():
			self.retryServicePlayTimer.stop()

	def playService(self, ref, checkParentalControl=True, forceRestart=False, adjust=True, ignoreStreamRelay=False, event=None, dvbiTarget=None, dvbiFallback=True, streamRetry=False, onlyServiceData=False):
		if exists("/proc/stb/lcd/symbol_signal") and hasattr(config.lcd, "mode"):
			with open("/proc/stb/lcd/symbol_signal", "w") as f:
				f.write("1" if ref and "0:0:0:0:0:0:0:0:0" not in ref.toString() and config.lcd.mode.value else "0")
		if ref is None:
			self.stopService()
			return 0
		if onlyServiceData and (ref.type != eServiceReference.idDVB or ref.getPath() or ref.flags & eServiceReference.isGroup):
			print("[Navigation] service-data playback requires a live DVB service")
			return 1
		session = None
		startPlayingServiceOrGroup = None
		count = isinstance(adjust, list) and len(adjust) or 0
		if count > 1 and adjust[0] == 0:
			session = adjust[1]
			if count == 3:
				startPlayingServiceOrGroup = adjust[2]
			adjust = adjust[0]
		oldref = self.currentlyPlayingServiceOrGroup
		current_service_source = None
		isStreamRelay = False
		isAsyncPlay = False
		InfoBarInstance = InfoBar.instance
		if InfoBarInstance:
			current_service_source = InfoBarInstance.session.screen["CurrentService"]
		if ref and oldref and ref == oldref and not forceRestart:
			print("[Navigation] ignore request to play already running service(1)")
			return 1
		if not streamRetry:
			self.cancelStreamRetry()
		print("[Navigation] playing", ref and ref.toString())

		self.currentlyPlayingServiceReference = ref
		self.currentlyPlayingServiceOrGroup = ref
		self.originalPlayingServiceReference = ref
		if InfoBarInstance and current_service_source:
			current_service_source.newService(ref)
			# InfoBarInstance.session.screen["Event_Now"].updateSource(self.currentlyPlayingServiceReference) # respect EIT
			# InfoBarInstance.session.screen["Event_Next"].updateSource(self.currentlyPlayingServiceReference) # respect EIT
			InfoBarInstance.serviceStarted()

		if not checkParentalControl or parentalControl.isServicePlayable(ref, boundFunction(self.playService, checkParentalControl=False, forceRestart=forceRestart, adjust=(count > 1 and [0, session] or adjust)), session=session):
			self.cancelServiceRetry()
			if ref.flags & eServiceReference.isGroup:
				oldref = self.currentlyPlayingServiceReference or eServiceReference()
				playref = getBestPlayableServiceReference(ref, oldref)
				if playref:
					if config.misc.use_ci_assignment.value and not isPlayableForCur(playref):
						alternative_ci_ref = ResolveCiAlternative(ref, playref)
						if alternative_ci_ref:
							playref = alternative_ci_ref
					if not ignoreStreamRelay:
						playref, isStreamRelay = streamrelay.streamrelayChecker(playref)
					if not isStreamRelay:
						playref, wrappererror = self.serviceHook(playref)
						if wrappererror:
							return 1
					print("[Navigation] playref", playref)
					if oldref and playref == oldref and not forceRestart:
						print("[Navigation] ignore request to play already running service(2)")
						return 1
					if checkParentalControl and not parentalControl.isServicePlayable(playref, boundFunction(self.playService, checkParentalControl=False, forceRestart=forceRestart, adjust=(count > 1 and [0, session, ref] or adjust)), session=session):
						if self.currentlyPlayingServiceOrGroup and InfoBarInstance and InfoBarInstance.servicelist.servicelist.setCurrent(self.currentlyPlayingServiceOrGroup, adjust):
							self.currentlyPlayingServiceOrGroup = InfoBarInstance.servicelist.servicelist.getCurrent()
						return 1
				else:
					alternativeref = getBestPlayableServiceReference(ref, eServiceReference(), True)
					self.stopService()
					if alternativeref and self.pnav:
						self.currentlyPlayingServiceReference = alternativeref
						self.currentlyPlayingServiceOrGroup = ref
						if self.pnav.playService(alternativeref):
							print("[Navigation] Failed to start: ", alternativeref.toString())
							self.currentlyPlayingServiceReference = None
							self.currentlyPlayingServiceOrGroup = None
							if streamrelay.checkService(oldref):
								print("[Navigation] Streaming was active -> try again")  # use timer to give the streamserver the time to deallocate the tuner
								self.retryServicePlayTimer = eTimer()
								self.retryServicePlayTimer.callback.append(boundFunction(self.playService, ref, checkParentalControl, forceRestart, adjust))
								self.retryServicePlayTimer.start(500, True)
						else:
							print("[Navigation] alternative ref as simulate: ", alternativeref.toString())
					return 0
			else:
				playref = ref
			if self.pnav:
				# Let native navigation hand over a live SDR session before stopping
				# the old service. Hooks and extensions resolve the final target first;
				# native navigation checks whether the receiver can actually be reused.
				keepSDRReceiver = (not forceRestart
					and oldref and oldref.type == 4115 and playref.type == 4115
					and oldref.getPath().startswith("dab://rtlsdr/") and oldref.getPath() == playref.getPath())
				if (not SystemInfo["FCCactive"] and not keepSDRReceiver) or (forceRestart and oldref and oldref.type == 4115):
					self.pnav.stopService()
				else:
					self.skipServiceReferenceReset = True
				# The addon registers only verified equivalents. The native resolver
				# has an empty map by default and performs no I/O on the zap path.
				dvbiRef = dvbiTarget or getDVBIFallbackService(playref, dvbiFallback)
				if playref.getPath().startswith("dvbi://") and dvbiRef is None:
					dvbiRef = getDVBIPlaybackService(playref, eServiceReference())
					if dvbiRef is None and getDVBIServiceAvailability(playref) < 0:
						if InfoBarInstance:
							InfoBarInstance.session.showInfo(_("This channel is currently off air."), timeout=8)
						return 1
				isDVBI = dvbiRef is not None or playref.getPath().startswith("dvbi://")
				playref = dvbiRef or playref
				self.currentlyPlayingServiceReference = playref
				if not ignoreStreamRelay:
					playref, isStreamRelay = streamrelay.streamrelayChecker(playref)
				if not isStreamRelay:
					playref, wrappererror = self.serviceHook(playref)
					if wrappererror:
						if keepSDRReceiver:
							self.pnav.stopService()
							self.skipServiceReferenceReset = False
						return 1
					if SystemInfo["FCCactive"] and "%3a//" in ref.toString():
						self.pnav.stopService()

				originalPlayref = playref.toString()
				for extensionFunc in Navigation.playServiceExtensions:
					ret = extensionFunc(self, playref, event, InfoBarInstance)
					if isinstance(ret, (ServiceReference, eServiceReference)):
						playref = ret
					else:
						playref, isAsyncPlay = ret
					if isAsyncPlay or playref.toString() != originalPlayref:
						break
				if onlyServiceData and isAsyncPlay:
					print("[Navigation] service-data playback cannot be deferred by an extension")
					self.currentlyPlayingServiceReference = None
					self.originalPlayingServiceReference = None
					self.currentlyPlayingServiceOrGroup = None
					self.skipServiceReferenceReset = False
					return 1
				if keepSDRReceiver and isAsyncPlay:
					self.pnav.stopService()
					self.skipServiceReferenceReset = False
				print(f"[Navigation] Playref is '{playref.toString()}'.")
				# Keep the delivery route separate from the logical channel used for EPG.
				self.isCurrentServiceDVBI = isDVBI and "://" in playref.getPath()
				self.dvbiPlaybackService = playref if isDVBI else None
				print("[Navigation] playref", playref.toString())
				self.currentlyPlayingServiceOrGroup = ref
				if startPlayingServiceOrGroup and startPlayingServiceOrGroup.flags & eServiceReference.isGroup and not ref.flags & eServiceReference.isGroup:
					self.currentlyPlayingServiceOrGroup = startPlayingServiceOrGroup
				if InfoBarInstance and InfoBarInstance.servicelist.servicelist.setCurrent(ref, adjust):
					self.currentlyPlayingServiceOrGroup = InfoBarInstance.servicelist.servicelist.getCurrent()
				setPriorityFrontend = False
				if SystemInfo["DVB-T_priority_tuner_available"] or SystemInfo["DVB-C_priority_tuner_available"] or SystemInfo["DVB-S_priority_tuner_available"] or SystemInfo["ATSC_priority_tuner_available"]:
					str_service = self.currentlyPlayingServiceReference.toString()
					if '%3a//' not in str_service and not str_service.rsplit(":", 1)[1].startswith("/"):
						type_service = self.currentlyPlayingServiceReference.getUnsignedData(4) >> 16
						match type_service:
							case 0xEEEE:
								if SystemInfo["DVB-T_priority_tuner_available"] and config.usage.frontend_priority_dvbt.value != "-2":
									if config.usage.frontend_priority_dvbt.value != config.usage.frontend_priority.value:
										setPreferredTuner(int(config.usage.frontend_priority_dvbt.value))
										setPriorityFrontend = True
								if SystemInfo["ATSC_priority_tuner_available"] and config.usage.frontend_priority_atsc.value != "-2":
									if config.usage.frontend_priority_atsc.value != config.usage.frontend_priority.value:
										setPreferredTuner(int(config.usage.frontend_priority_atsc.value))
										setPriorityFrontend = True
							case 0xFFFF:
								if SystemInfo["DVB-C_priority_tuner_available"] and config.usage.frontend_priority_dvbc.value != "-2":
									if config.usage.frontend_priority_dvbc.value != config.usage.frontend_priority.value:
										setPreferredTuner(int(config.usage.frontend_priority_dvbc.value))
										setPriorityFrontend = True
								if SystemInfo["ATSC_priority_tuner_available"] and config.usage.frontend_priority_atsc.value != "-2":
									if config.usage.frontend_priority_atsc.value != config.usage.frontend_priority.value:
										setPreferredTuner(int(config.usage.frontend_priority_atsc.value))
										setPriorityFrontend = True
							case _:
								if SystemInfo["DVB-S_priority_tuner_available"] and config.usage.frontend_priority_dvbs.value != "-2":
									if config.usage.frontend_priority_dvbs.value != config.usage.frontend_priority.value:
										setPreferredTuner(int(config.usage.frontend_priority_dvbs.value))
										setPriorityFrontend = True
				if (config.misc.softcam_streamrelay_delay.value and self.isCurrentServiceStreamRelay) or (self.firstStart and isStreamRelay):
					self.skipServiceReferenceReset = False
					self.isCurrentServiceStreamRelay = False
					self.currentlyPlayingServiceReference = None
					self.currentlyPlayingServiceOrGroup = None
					print("[Navigation] Streamrelay was active -> delay the zap till tuner is freed")
					self.retryServicePlayTimer = eTimer()
					self.retryServicePlayTimer.callback.append(boundFunction(self.playService, ref, checkParentalControl, forceRestart, adjust, onlyServiceData=onlyServiceData))
					delay = 2000 if self.firstStart else config.misc.softcam_streamrelay_delay.value
					self.firstStart = False
					self.retryServicePlayTimer.start(delay, True)
					return 0
				elif not isAsyncPlay and (self.pnav.playServiceWithoutDecoding(playref) if onlyServiceData else self.pnav.playService(playref)):
					if self.dvbiFailureService is not None:
						# A synchronous native tune failure already queued recovery.
						# Keep its references alive for the deferred identity check.
						self.skipServiceReferenceReset = False
						return 0
					print(f"[Navigation] Failed to start '{playref.toString()}'.")
					self.currentlyPlayingServiceReference = None
					self.originalPlayingServiceReference = None
					self.currentlyPlayingServiceOrGroup = None
					if onlyServiceData:
						self.skipServiceReferenceReset = False
						if setPriorityFrontend:
							setPreferredTuner(int(config.usage.frontend_priority.value))
						return 1
					if oldref and ("://" in oldref.getPath() or streamrelay.checkService(oldref)):
						print("[Navigation] Streaming was active -> try again")  # use timer to give the streamserver the time to deallocate the tuner
						self.retryServicePlayTimer = eTimer()
						self.retryServicePlayTimer.callback.append(boundFunction(self.playService, ref, checkParentalControl, forceRestart, adjust))
						delay = 500 if not SystemInfo["FBCTuner"] else 1000
						self.retryServicePlayTimer.start(delay, True)
				self.skipServiceReferenceReset = False
				if isStreamRelay and not self.isCurrentServiceStreamRelay:
					self.isCurrentServiceStreamRelay = True
				if InfoBarInstance and "%3a//" in playref.toString() and not isAsyncPlay:
					self.originalPlayingServiceReference = None
					InfoBarInstance.serviceStarted()
				if setPriorityFrontend:
					setPreferredTuner(int(config.usage.frontend_priority.value))
				return 0
		elif oldref and InfoBarInstance and InfoBarInstance.servicelist.servicelist.setCurrent(oldref, adjust):
			self.currentlyPlayingServiceOrGroup = InfoBarInstance.servicelist.servicelist.getCurrent()
		return 1

	def serviceHook(self, ref):
		wrappererror = None
		nref = ref
		if hasattr(nref, "getPath"):
			for p in plugins.getPlugins(PluginDescriptor.WHERE_PLAYSERVICE):
				(newurl, errormsg) = p(service=nref)
				if errormsg:
					wrappererror = _("Error getting link via %s\n%s") % (p.name, errormsg)
					break
				elif newurl:
					nref.setCompareSref(newurl)
					break
			if wrappererror:
				Toast.instance.showToast(text=wrappererror, toastType=Toast.TYPE_ERROR, timeout=5, replaceId="channelzapwrapper")
		return nref, wrappererror

	def getCurrentlyPlayingServiceReference(self):
		return self.currentlyPlayingServiceReference

	def getCurrentlyPlayingServiceOrGroup(self):
		return self.currentlyPlayingServiceOrGroup

	def getCurrentServiceReferenceOriginal(self):
		return self.originalPlayingServiceReference or self.currentlyPlayingServiceOrGroup

	def getCurrentServiceRef(self):
		curPlayService = self.getCurrentService()
		info = curPlayService and curPlayService.info()
		return info and info.getInfoString(iServiceInformation.sServiceref)

	def isCurrentServiceIPTV(self):
		ref = self.getCurrentServiceRef()
		ref = ref and eServiceReference(ref)
		path = ref and ref.getPath()
		return path and not path.startswith("/") and ref.type in [0x1, 0x1001, 0x138A, 0x1389]

	def recordService(self, ref, simulate=False, type=pNavigation.isUnknownRecording):
		service = None
		if not simulate:
			print("[Navigation] recording service:", (ref and ref.toString()))
		if isinstance(ref, ServiceReference):
			ref = ref.ref
		if ref:
			if ref.flags & eServiceReference.isGroup:
				ref = getBestPlayableServiceReference(ref, eServiceReference(), simulate)
			handler = getattr(self, "ipToSAT", None)
			if simulate and handler is None:
				# Plugins are loaded before Navigation, but their session handlers start later.
				handler = getattr(modules.get("Plugins.Extensions.IPToSAT.plugin"), "IPToSAT", None)
			if simulate and hasattr(handler, "resolveRecordingReference"):
				try:
					ref = handler.resolveRecordingReference(ref)
				except (OSError, ValueError):
					print("[Navigation] IPToSAT could not resolve the simulated recording service.")
					return None
			if type != (pNavigation.isPseudoRecording | pNavigation.isFromEPGrefresh):
				ref, isStreamRelay = streamrelay.streamrelayChecker(ref)
			for f in Navigation.recordServiceExtensions:
				ref = f(self, ref)
			service = ref and self.pnav and self.pnav.recordService(ref, simulate, type)
			if service is None:
				print("[Navigation] record returned non-zero")
		return service

	def recordTimeshiftService(self, ref):
		if (ref is None or ref.type != eServiceReference.idServiceMP3
				or not ref.getPath().startswith(("http://", "https://")) or self.pnav is None):
			print("[Navigation] invalid IPToSAT timeshift recording reference")
			return None
		return self.pnav.recordService(ref, False, pNavigation.isUnknownRecording)

	def restartService(self):
		self.playService(self.currentlyPlayingServiceOrGroup, forceRestart=True)

	def stopRecordService(self, service):
		ret = -1
		if service and isinstance(service, iRecordableServicePtr):
			ret = self.pnav and self.pnav.stopRecordService(service)
		return ret

	def streamStatusChangedCB(self, status, sref, host):
		if "127.0.0.1" in host:  # Ignore local host.
			return
		print(f"[Navigation] Stream status changed: {status}, {sref}, {host}.")
		wasStreaming = bool(self.activeStreamings)
		key = (host or "", sref or "")
		if status == 0:
			ref, count = self.activeStreamingsByClient.get(key, (sref, 0))
			self.activeStreamingsByClient[key] = (ref, count + 1)
		else:
			ref, count = self.activeStreamingsByClient.get(key, (sref, 0))
			if count > 1:
				self.activeStreamingsByClient[key] = (ref, count - 1)
			else:
				self.activeStreamingsByClient.pop(key, None)
		self.activeStreamings = list(dict.fromkeys(ref for ref, count in self.activeStreamingsByClient.values() if ref))

		if wasStreaming != bool(self.activeStreamings):
			for x in self.record_event:
				x(None, iRecordableService.evStart if self.activeStreamings else iRecordableService.evEnd)

	def getRecordings(self, simulate=False, type=pNavigation.isAnyRecording):
		if ((type == pNavigation.isAnyRecording) or (type & pNavigation.isStreaming == pNavigation.isStreaming)) and self.activeStreamings:
			return self.pnav and self.pnav.getRecordings(simulate, type) + self.activeStreamings
		else:
			return self.pnav and self.pnav.getRecordings(simulate, type)

	def getCurrentService(self):
		if not self.currentlyPlayingService:
			self.currentlyPlayingService = self.pnav and self.pnav.getCurrentService()
		return self.currentlyPlayingService

	def getAnyRecordingsCount(self):
		return len(self.getRecordings(False, pNavigation.isAnyRecording))

	def getIndicatorRecordingsCount(self):
		return len(self.getRecordings(False, recType(config.recording.show_rec_symbol_for_rec_types.getValue())))

	def getRealRecordingsCount(self):
		return len(self.getRecordings(False, pNavigation.isRealRecording))

	def getRecordingsCheckBeforeActivateDeepStandby(self, modifyTimer=True):  # Only for "real" recordings.
		now = time()
		rec = self.RecordTimer.isRecording()
		nextRecTime = self.RecordTimer.getNextRecordingTime()
		if rec or (nextRecTime > 0 and (nextRecTime - now) < 360):
			if modifyTimer:
				# Set the after-event of the chain of recordings to deep standby
				# so that the record timer shuts the box down after the recording(s).
				lastRecordEnd = 0
				for timer in self.RecordTimer.timer_list:
					if lastRecordEnd == 0 or lastRecordEnd >= timer.begin:
						if not timer.justplay and timer.afterEvent != RecordTimer.AFTEREVENT.DEEPSTANDBY:
							timer.afterEvent = RecordTimer.AFTEREVENT.DEEPSTANDBY
							print("[Navigation] Set after-event for recording '%s' to deep standby." % timer.name)
						if timer.end > lastRecordEnd:
							lastRecordEnd = timer.end + 900
			rec = True
		return rec

	def stopService(self):
		self.cancelStreamRetry()
		self.cancelServiceRetry()
		if self.pnav:
			self.pnav.stopService()
		self.currentlyPlayingServiceReference = None
		self.currentlyPlayingServiceOrGroup = None
		if exists("/proc/stb/lcd/symbol_signal"):
			with open("/proc/stb/lcd/symbol_signal", "w") as f:
				f.write("0")

	def pause(self, p):
		return self.pnav and self.pnav.pause(p)

	def shutdown(self):
		self.cancelServiceRetry()
		self.RecordTimer.shutdown()
		self.PowerTimer.shutdown()
		self.ServiceHandler = None
		self.pnav = None

	def stopUserServices(self):
		self.stopService()

	def getClientsStreaming(self):
		return eStreamServer.getInstance() and eStreamServer.getInstance().getConnectedClients()
