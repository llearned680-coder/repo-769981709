////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_smart_terrain_registry.cpp
//	Created 	: 20.09.2005
//  Modified 	: 20.09.2005
//	Author		: Dmitriy Iassenev
//	Description : ALife smart terrain registry
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "alife_smart_terrain_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "alife_diagnostic_log.h"

CALifeSmartTerrainRegistry::~CALifeSmartTerrainRegistry()
{
}

void CALifeSmartTerrainRegistry::add(CSE_ALifeDynamicObject* object)
{
	CSE_ALifeSmartZone* zone = smart_cast<CSE_ALifeSmartZone*>(object);
	if (!zone)
		return;

	OBJECTS::const_iterator I = objects().find(object->ID);
	if (I != objects().end())
	{
		ALifeDiagLog("WARNING: Smart terrain [%d][%s] is already registered in CALifeSmartTerrainRegistry!", 
			object->ID, object->name_replace());
		return;
	}

	m_objects.insert(std::make_pair(object->ID, zone));
}

void CALifeSmartTerrainRegistry::remove(CSE_ALifeDynamicObject* object)
{
	CSE_ALifeSmartZone* zone = smart_cast<CSE_ALifeSmartZone*>(object);
	if (!zone)
		return;

	OBJECTS::iterator I = m_objects.find(object->ID);
	if (I == m_objects.end())
	{
		ALifeDiagLog("WARNING: Attempted to unregister unknown smart terrain [%d][%s]!", 
			object->ID, object->name_replace());
		return;
	}

	m_objects.erase(I);
}
