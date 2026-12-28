#include <lib/nav/core.h>
#include <lib/service/service.h>
#include <lib/service/event.h>
#include <lib/base/eerror.h>

DEFINE_REF(pNavigation);

pNavigation::pNavigation(int decoder)
{
	ePtr<iServiceHandler> service_center;
	eServiceCenter::getInstance(service_center);

	ASSERT(service_center);
	m_core = new eNavigation(service_center, decoder);

	m_core->connectEvent(sigc::mem_fun(*this, &pNavigation::navEvent), m_nav_event_connection);
	m_core->connectRecordEvent(sigc::mem_fun(*this, &pNavigation::navRecordEvent), m_nav_record_event_connection);
}

pNavigation::~pNavigation()
{
	stopAuxiliaryFile();
}

RESULT pNavigation::playService(const eServiceReference &service)
{
	stopAuxiliaryFile();
	return m_core->playService(service);
}

RESULT pNavigation::playServiceWithoutDecoding(const eServiceReference &service)
{
	stopAuxiliaryFile();
	return m_core->playServiceWithoutDecoding(service);
}

RESULT pNavigation::playAuxiliaryFile(const eServiceReference &service)
{
	if (!m_core->isRunningWithoutDecoding() || m_auxiliary_service
		|| (service.type != eServiceReference::idServiceMP3 && service.type != eServiceReference::idDVB)
		|| service.path.empty() || service.path[0] != '/')
		return -1;

	ePtr<iPlayableService> current;
	m_core->getCurrentService(current);
	if (!current)
		return -1;

	ePtr<iServiceHandler> service_center;
	eServiceCenter::getInstance(service_center);
	eServiceReference auxiliary_reference(service);
	if (auxiliary_reference.type == eServiceReference::idDVB)
		auxiliary_reference.flags |= eServiceReference::isAuxiliaryGrowingFile;
	if (!service_center || service_center->play(auxiliary_reference, m_auxiliary_service) || !m_auxiliary_service)
	{
		m_auxiliary_service = 0;
		return -1;
	}

	ePtr<iPlayableService> auxiliary = m_auxiliary_service;
	if (auxiliary->connectEvent(sigc::mem_fun(*this, &pNavigation::auxiliaryEvent), m_auxiliary_event_connection))
	{
		m_auxiliary_service = 0;
		return -1;
	}
	RESULT result = auxiliary->start();
	if (result || m_auxiliary_service.getPtrString() != auxiliary.getPtrString())
	{
		stopAuxiliaryFile();
		return -1;
	}
	return 0;
}

RESULT pNavigation::stopAuxiliaryFile()
{
	if (!m_auxiliary_service)
		return 0;
	ePtr<iPlayableService> auxiliary = m_auxiliary_service;
	m_auxiliary_service = 0;
	m_auxiliary_event_connection = 0;
	return auxiliary->stop();
}

RESULT pNavigation::getAuxiliaryService(ePtr<iPlayableService> &service)
{
	service = m_auxiliary_service;
	return service ? 0 : -1;
}

RESULT pNavigation::setPiPService(const eServiceReference &service)
{
	return m_core->setPiPService(service);
}

RESULT pNavigation::getCurrentService(ePtr<iPlayableService> &service)
{
	return m_core->getCurrentService(service);
}

RESULT pNavigation::pause(int p)
{
	return m_core->pause(p);
}

RESULT pNavigation::stopService()
{
	stopAuxiliaryFile();
	return m_core->stopService();
}

RESULT pNavigation::clearPiPService()
{
	return m_core->clearPiPService();
}

RESULT pNavigation::recordService(const eServiceReference &ref, ePtr<iRecordableService> &service, bool simulate, RecordType type)
{
	return m_core->recordService(ref, service, simulate, type);
}

RESULT pNavigation::stopRecordService(ePtr<iRecordableService> &service)
{
	return m_core->stopRecordService(service);
}

RESULT pNavigation::stopRecordServiceConfirmed(ePtr<iRecordableService> &service)
{
	return m_core->stopRecordServiceConfirmed(service);
}

void pNavigation::getRecordings(std::vector<ePtr<iRecordableService> > &recordings, bool simulate, RecordType type)
{
	m_core->getRecordings(recordings, simulate, type);
}

void pNavigation::getRecordingsServicesOnly(std::vector<eServiceReference> &services, RecordType type)
{
	m_core->getRecordingsServicesOnly(services, type);
}

void pNavigation::getRecordingsTypesOnly(std::vector<RecordType> &returnedTypes, RecordType type)
{
	m_core->getRecordingsTypesOnly(returnedTypes, type);
}

void pNavigation::getRecordingsSlotIDsOnly(std::vector<int> &slotids, RecordType type)
{
	m_core->getRecordingsSlotIDsOnly(slotids, type);
}

std::map<ePtr<iRecordableService>, eServiceReference, std::less<iRecordableService*> > pNavigation::getRecordingsServices(RecordType type)
{
	return m_core->getRecordingsServices(type);
}

void pNavigation::navEvent(int event)
{
	if (event == iPlayableService::evEnd)
		stopAuxiliaryFile();
	m_event(event);
}

void pNavigation::auxiliaryEvent(iPlayableService *service, int event)
{
	if (service == m_auxiliary_service)
		m_auxiliary_event(event);
}

void pNavigation::navRecordEvent(ePtr<iRecordableService> service, int event)
{
		/* just relay the events here. */
	m_record_event(service, event);
}
