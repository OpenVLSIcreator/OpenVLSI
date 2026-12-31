// The part of expat's interface KLayout reads its files with (tl/tlXMLParser.cc), written for this build: xml.cpp
#pragma once
#define XMLCALL
typedef char XML_Char;
typedef struct XmlReader* XML_Parser;
enum XML_Status { XML_STATUS_ERROR = 0, XML_STATUS_OK = 1 };
enum XML_Error { XML_ERROR_NONE = 0, XML_ERROR_SYNTAX = 1 };
typedef void (*XML_StartElementHandler)(void*, const XML_Char*, const XML_Char**);
typedef void (*XML_EndElementHandler)(void*, const XML_Char*);
typedef void (*XML_CharacterDataHandler)(void*, const XML_Char*, int);
XML_Parser XML_ParserCreate(const XML_Char* encoding);
void XML_ParserFree(XML_Parser);
void XML_ParserReset(XML_Parser, const XML_Char* encoding);
void XML_SetUserData(XML_Parser, void*);
void XML_SetElementHandler(XML_Parser, XML_StartElementHandler, XML_EndElementHandler);
void XML_SetCharacterDataHandler(XML_Parser, XML_CharacterDataHandler);
XML_Status XML_Parse(XML_Parser, const char*, int, int final);
XML_Error XML_GetErrorCode(XML_Parser);
const char* XML_ErrorString(XML_Error);
int XML_GetCurrentLineNumber(XML_Parser);
int XML_GetCurrentColumnNumber(XML_Parser);
#define XML_GetErrorLineNumber XML_GetCurrentLineNumber
#define XML_GetErrorColumnNumber XML_GetCurrentColumnNumber
