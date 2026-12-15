#include "stdafx.h"
#pragma hdrstop

#include "xrXMLParser.h"
#include "../xrCore/profiler.h"
#include <share.h>

extern void XMLLuaCallback(CXml &m_xml, LPCSTR xml_string);

// =========================================================================
// Безопасный логгер: использует CRT FILE* вместо FS, что гарантирует
// отсутствие падений при выходе из игры (Crash on exit) при выгрузке DLL
// =========================================================================
static xrCriticalSection dxml_log_cs;
static FILE* dxml_log_file = nullptr;

XRXMLPARSER_API void LogDXML(LPCSTR format, ...)
{
	dxml_log_cs.Enter();

	if (!dxml_log_file)
	{
		string_path log_path;
		if (FS.path_exist("$logs$"))
		{
			FS.update_path(log_path, "$logs$", "dxml_diagnostic.log");
			dxml_log_file = _fsopen(log_path, "wb", _SH_DENYWR);
			if (dxml_log_file)
			{
				fputs("=== [DXML & UI XML Diagnostic Log Started] ===\r\n", dxml_log_file);
				fflush(dxml_log_file);
			}
		}
	}

	if (dxml_log_file)
	{
		va_list mark;
		string2048 buf;
		va_start(mark, format);
		int sz = _vsnprintf(buf, sizeof(buf) - 3, format, mark);
		va_end(mark);

		if (sz > 0)
		{
			xr_strcat(buf, "\r\n");
			fputs(buf, dxml_log_file);
			fflush(dxml_log_file);
		}
	}

	// Дублируем в основной лог игры
	va_list mark_main;
	string2048 buf_main;
	va_start(mark_main, format);
	_vsnprintf(buf_main, sizeof(buf_main) - 1, format, mark_main);
	va_end(mark_main);
	Msg("%s", buf_main);

	dxml_log_cs.Leave();
}

XRXMLPARSER_API CXml::CXml()
	: m_root(NULL),
	  m_pLocalRoot(NULL)
{
}

XRXMLPARSER_API CXml::~CXml()
{
	ClearInternal();
}

void CXml::ClearInternal()
{
	m_Doc.Clear();
}

void ParseFile(LPCSTR path, CMemoryWriter& W, IReader* F, CXml* xml)
{
	string4096 str;

	while (!F->eof())
	{
		F->r_string(str, sizeof(str));

		if (str[0] && (str[0] == '#') && strstr(str, "#include"))
		{
			string256 inc_name;
			if (_GetItem(str, 1, inc_name, '"'))
			{
				IReader* I = NULL;

				if (strstr(inc_name, "*.xml"))
				{
					FS_FileSet fset;
					FS.file_list(fset, path, FS_ListFiles, inc_name);

					for (FS_FileSet::iterator it = fset.begin(); it != fset.end(); it++)
					{
						LPCSTR file_name = it->name.c_str();

						if (file_name == strstr(file_name, "ui\\"))
						{
							shared_str fn = xml->correct_file_name("ui", strchr(file_name, '\\') + 1);
							string_path buff;
							strconcat(sizeof(buff), buff, "ui\\", fn.c_str());

							I = FS.r_open(path, buff);

							if (!I)
							{
								LogDXML("! [XML PARSE ERROR] File: %s. Can't find include file: %s", path, inc_name);
								string1024 err_str;
								xr_sprintf(err_str, "XML file[%s] parsing failed. Can't find include file:[%s]", path, inc_name);
								R_ASSERT2(false, err_str);
							}

							ParseFile(path, W, I, xml);
							FS.r_close(I);
						}
						else
						{
							I = FS.r_open(path, it->name.c_str());

							if (!I)
							{
								LogDXML("! [XML PARSE ERROR] File: %s. Can't find include file: %s", path, inc_name);
								string1024 err_str;
								xr_sprintf(err_str, "XML file[%s] parsing failed. Can't find include file:[%s]", path, inc_name);
								R_ASSERT2(false, err_str);
							}

							ParseFile(path, W, I, xml);
							FS.r_close(I);
						}
					}
				}
				else if (inc_name == strstr(inc_name, "ui\\"))
				{
					shared_str fn = xml->correct_file_name("ui", strchr(inc_name, '\\') + 1);
					string_path buff;
					strconcat(sizeof(buff), buff, "ui\\", fn.c_str());
					I = FS.r_open(path, buff);
				}

				if (!strstr(inc_name, "*.xml"))
				{
					if (!I)
						I = FS.r_open(path, inc_name);

					if (!I)
					{
						LogDXML("! [XML PARSE ERROR] File: %s. Can't find include file: %s", path, inc_name);
						string1024 err_str;
						xr_sprintf(err_str, "XML file[%s] parsing failed. Can't find include file:[%s]", path, inc_name);
						R_ASSERT2(false, err_str);
					}
					ParseFile(path, W, I, xml);
					FS.r_close(I);
				}
			}
		}
		else
			W.w_string(str);
	}
}

void CXml::Load(LPCSTR path_alias, LPCSTR path, LPCSTR _xml_filename)
{
	shared_str fn = correct_file_name(path, _xml_filename);

	string_path str;
	xr_sprintf(str, "%s\\%s", path, *fn);
	return Load(path_alias, str);
}

// инициализация и загрузка XML файла
void CXml::Load(LPCSTR path, LPCSTR xml_filename)
{
	PROF_EVENT("XML.Load");
	PROF_TAG("File", xml_filename);
	xr_strcpy(m_xml_file_name, xml_filename);

	IReader* F = FS.r_open(path, xml_filename);
	if (!F)
	{
		LogDXML("! [XML ERROR] Failed to open XML file: %s in path: %s", xml_filename, path);
		R_ASSERT2(F, xml_filename);
	}

	CMemoryWriter W;
	ParseFile(path, W, F, this);
	W.w_stringZ("");
	FS.r_close(F);

	LPCSTR original_xml_content = (LPCSTR)W.pointer();

	// Сначала даем DXML (Lua) возможность модифицировать текст файла
	{
		PROF_EVENT("XML.DXMLCallback");
		XMLLuaCallback(*this, original_xml_content);
	}

	// Если DXML уже вызвал LoadFromString и загрузил дерево, парсить оригинал не нужно!
	if (!m_root && !m_Doc.FirstChildElement())
	{
		PROF_EVENT("XML.ParseOriginal");
		m_Doc.Parse(&m_Doc, original_xml_content);

		if (m_Doc.Error())
		{
			LogDXML("! [XML ORIGINAL SYNTAX ERROR] File: %s (Row: %d, Col: %d) Desc: %s", 
				m_xml_file_name, m_Doc.ErrorRow(), m_Doc.ErrorCol(), m_Doc.ErrorDesc());

			string1024 str;
			xr_sprintf(str, "Original XML file:%s value:%s errDescr:%s", m_xml_file_name, m_Doc.Value(), m_Doc.ErrorDesc());
			R_ASSERT2(false, str);
		}

		m_root = m_Doc.FirstChildElement();
	}
}

void CXml::LoadFromString(LPCSTR xml_string)
{
	PROF_EVENT("XML.ParseFromString");
	ClearInternal();
	m_Doc.Parse(&m_Doc, xml_string);
	if (m_Doc.Error())
	{
		// Четкое разделение: здесь синтаксическая ошибка внесена DXML-скриптом!
		LogDXML("! [DXML MODIFIED SYNTAX ERROR] Lua DXML patch broke syntax in file: %s (Row: %d, Col: %d) Desc: %s", 
			m_xml_file_name, m_Doc.ErrorRow(), m_Doc.ErrorCol(), m_Doc.ErrorDesc());

		string1024 str;
		xr_sprintf(str, "DXML Patch Syntax Error in file:%s | Row:%d Col:%d | Desc:%s", 
			m_xml_file_name, m_Doc.ErrorRow(), m_Doc.ErrorCol(), m_Doc.ErrorDesc());
		R_ASSERT2(false, str);
	}

	m_root = m_Doc.FirstChildElement();
}

XML_NODE* CXml::NavigateToNode(XML_NODE* start_node, LPCSTR path, int node_index)
{
	if (!start_node || !path)
	{
		LogDXML("! [XML ERROR] NavigateToNode invalid parameters (start_node: %p, path: %s) in file: %s", 
			start_node, path ? path : "NULL", m_xml_file_name);
		return NULL;
	}

	XML_NODE* node = NULL;
	XML_NODE* node_parent = NULL;

	// Защита от переполнения стека: буфер увеличен до 1024 байт с безопасным копированием
	string1024 buf_str;
	if (xr_strlen(path) >= sizeof(buf_str))
	{
		LogDXML("! [XML BUFFER OVERFLOW] Path is too deep/long (%u chars): '%s' in file: %s", 
			(u32)xr_strlen(path), path, m_xml_file_name);
		return NULL;
	}
	xr_strcpy(buf_str, path);

	char seps[] = ":";
	char* token;
	int tmp = 0;

	token = strtok(buf_str, seps);

	if (token != NULL)
	{
		node = start_node->FirstChild(token);

		while (tmp++ < node_index && node)
		{
			node = start_node->IterateChildren(token, node);
		}
	}

	while (token != NULL)
	{
		token = strtok(NULL, seps);

		if (token != NULL)
		{
			if (node != 0)
			{
				node_parent = node;
				node = node_parent->FirstChild(token);
			}
			else
			{
				break;
			}
		}
	}

	return node;
}

XML_NODE* CXml::NavigateToNode(LPCSTR path, int node_index)
{
	return NavigateToNode(GetLocalRoot() ? GetLocalRoot() : GetRoot(), path, node_index);
}

XML_NODE* CXml::NavigateToNodeWithAttribute(LPCSTR tag_name, LPCSTR attrib_name, LPCSTR attrib_value)
{
	XML_NODE* root = GetLocalRoot() ? GetLocalRoot() : GetRoot();
	int tabsCount = GetNodesNum(root, tag_name);

	for (int i = 0; i < tabsCount; ++i)
	{
		LPCSTR result = ReadAttrib(root, tag_name, i, attrib_name, "");
		if (result && xr_strcmp(result, attrib_value) == 0)
		{
			return NavigateToNode(root, tag_name, i);
		}
	}
	return NULL;
}

LPCSTR CXml::Read(LPCSTR path, int index, LPCSTR default_str_val)
{
	XML_NODE* node = NavigateToNode(path, index);
	LPCSTR result = Read(node, default_str_val);
	return result;
}

LPCSTR CXml::Read(XML_NODE* start_node, LPCSTR path, int index, LPCSTR default_str_val)
{
	XML_NODE* node = NavigateToNode(start_node, path, index);
	LPCSTR result = Read(node, default_str_val);
	return result;
}

LPCSTR CXml::Read(XML_NODE* node, LPCSTR default_str_val)
{
	if (node == NULL)
	{
		return default_str_val;
	}

	node = node->FirstChild();
	if (!node)
		return default_str_val;

	TiXmlText* text = node->ToText();
	if (text) 
		return text->Value();

	return default_str_val;
}

int CXml::ReadInt(XML_NODE* node, int default_int_val)
{
	LPCSTR result_str = Read(node, NULL);

	if (result_str == NULL)
		return default_int_val;

	return atoi(result_str);
}

int CXml::ReadInt(LPCSTR path, int index, int default_int_val)
{
	LPCSTR result_str = Read(path, index, NULL);
	if (result_str == NULL)
		return default_int_val;

	return atoi(result_str);
}

int CXml::ReadInt(XML_NODE* start_node, LPCSTR path, int index, int default_int_val)
{
	LPCSTR result_str = Read(start_node, path, index, NULL);
	if (result_str == NULL)
		return default_int_val;

	return atoi(result_str);
}

float CXml::ReadFlt(LPCSTR path, int index, float default_flt_val)
{
	LPCSTR result_str = Read(path, index, NULL);
	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

float CXml::ReadFlt(XML_NODE* start_node, LPCSTR path, int index, float default_flt_val)
{
	LPCSTR result_str = Read(start_node, path, index, NULL);
	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

float CXml::ReadFlt(XML_NODE* node, float default_flt_val)
{
	LPCSTR result_str = Read(node, NULL);

	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

LPCSTR CXml::ReadAttrib(XML_NODE* start_node, LPCSTR path, int index,
                        LPCSTR attrib, LPCSTR default_str_val)
{
	XML_NODE* node = NavigateToNode(start_node, path, index);
	LPCSTR result = ReadAttrib(node, attrib, default_str_val);

	return result;
}

LPCSTR CXml::ReadAttrib(LPCSTR path, int index,
                        LPCSTR attrib, LPCSTR default_str_val)
{
	XML_NODE* node = NavigateToNode(path, index);
	LPCSTR result = ReadAttrib(node, attrib, default_str_val);
	return result;
}

LPCSTR CXml::ReadAttrib(XML_NODE* node, LPCSTR attrib, LPCSTR default_str_val)
{
	if (node == NULL)
	{
		return default_str_val;
	}

	TiXmlElement* el = node->ToElement();
	if (el)
	{
		LPCSTR result_str = el->Attribute(attrib);
		if (result_str)
			return result_str;
		
		return default_str_val;
	}
	else
	{
		LogDXML("! [XML ERROR] Node '%s' is not an element (file: %s)", node->Value(), m_xml_file_name);
		return default_str_val;
	}
}

int CXml::ReadAttribInt(XML_NODE* node, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str = ReadAttrib(node, attrib, NULL);

	if (result_str == NULL)
		return default_int_val;

	return atoi(result_str);
}

int CXml::ReadAttribInt(LPCSTR path, int index, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str = ReadAttrib(path, index, attrib, NULL);

	if (result_str == NULL)
		return default_int_val;

	return atoi(result_str);
}

int CXml::ReadAttribInt(XML_NODE* start_node, LPCSTR path, int index, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str = ReadAttrib(start_node, path, index, attrib, NULL);

	if (result_str == NULL)
		return default_int_val;
	return atoi(result_str);
}

float CXml::ReadAttribFlt(LPCSTR path, int index, LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str = ReadAttrib(path, index, attrib, NULL);

	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

float CXml::ReadAttribFlt(XML_NODE* start_node, LPCSTR path, int index, LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str = ReadAttrib(start_node, path, index, attrib, NULL);

	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

float CXml::ReadAttribFlt(XML_NODE* node, LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str = ReadAttrib(node, attrib, NULL);

	if (result_str == NULL)
		return default_flt_val;

	return (float)atof(result_str);
}

int CXml::GetNodesNum(LPCSTR path, int index, LPCSTR tag_name)
{
	XML_NODE* node = NULL;

	XML_NODE* root = GetLocalRoot() ? GetLocalRoot() : GetRoot();
	if (path != NULL)
	{
		node = NavigateToNode(path, index);

		if (node == NULL)
			node = root;
	}
	else
		node = root;

	if (node == NULL) return 0;

	return GetNodesNum(node, tag_name);
}

int CXml::GetNodesNum(XML_NODE* node, LPCSTR tag_name)
{
	if (node == NULL) return 0;

	XML_NODE* el = NULL;

	if (!tag_name)
		el = node->FirstChild();
	else
		el = node->FirstChild(tag_name);

	int result = 0;

	while (el)
	{
		++result;
		if (!tag_name)
			el = el->NextSibling();
		else
			el = el->NextSibling(tag_name);
	}

	return result;
}

// нахождение элемента по его атрибуту
XML_NODE* CXml::SearchForAttribute(LPCSTR path, int index, LPCSTR tag_name, LPCSTR attrib, LPCSTR attrib_value_pattern)
{
	XML_NODE* start_node = NavigateToNode(path, index);
	XML_NODE* result = SearchForAttribute(start_node, tag_name, attrib, attrib_value_pattern);
	return result;
}

XML_NODE* CXml::SearchForAttribute(XML_NODE* start_node, LPCSTR tag_name, LPCSTR attrib, LPCSTR attrib_value_pattern)
{
	while (start_node)
	{
		TiXmlElement* el = start_node->ToElement();
		if (el)
		{
			LPCSTR attribStr = el->Attribute(attrib);
			LPCSTR valueStr = el->Value();

			if (attribStr && 0 == xr_strcmp(attribStr, attrib_value_pattern) &&
				valueStr && 0 == xr_strcmp(valueStr, tag_name))
			{
				return el;
			}
		}

		XML_NODE* newEl = start_node->FirstChild(tag_name);
		newEl = SearchForAttribute(newEl, tag_name, attrib, attrib_value_pattern);
		if (newEl)
			return newEl;

		start_node = start_node->NextSibling(tag_name);
	}
	return NULL;
}

#ifdef DEBUG // debug & mixed

LPCSTR CXml::CheckUniqueAttrib (XML_NODE* start_node, LPCSTR tag_name, LPCSTR attrib_name)
{
	m_AttribValues.clear_not_free();

	int tags_num = GetNodesNum(start_node, tag_name);

	for(int i = 0; i < tags_num; i++)
	{
		LPCSTR attrib = ReadAttrib(start_node, tag_name, i, attrib_name, NULL);
		
		xr_vector<shared_str>::iterator it = std::find(m_AttribValues.begin(), m_AttribValues.end(), attrib);

		if(m_AttribValues.end() != it) 
			return attrib;
		 
		m_AttribValues.push_back(attrib);
	}
	return NULL;
}
#endif